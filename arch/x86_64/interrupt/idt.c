/*
 * Copyright (C) 2025 Roy Roy123ty@hotmail.com
 *
 * This file is part of Solum OS
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

/*
 * x86_64 GDT, IDT, and 8259 PIC driver.
 *
 * The GDT provides flat ring-0 code/data segments plus a TSS used to
 * switch RSP0 on syscall/interrupt entry. The IDT is loaded with 256
 * interrupt gates; all entries point at small asm stubs (isr_stub.S)
 * that push the vector number and call isr_handler_c().
 *
 * The 8259 PIC is remapped so that master IRQs land at vectors 32..39
 * and slave IRQs at 40..47, leaving the first 32 IDT entries for CPU
 * exceptions. We mask everything by default; individual drivers
 * unmask the IRQs they care about via pic_unmask().
 */

#include <stdint.h>
#include <string.h>
#include "interrupt/idt.h"
#include "drivers/port/port.h"
#include "kernel/interrupt/interrupt.h"
#include "kernel/msg/printk.h"

/* -------- GDT -------- */

static struct gdt_entry gdt[7] __attribute__((aligned(16)));
struct tss_entry tss __attribute__((aligned(16)));
static struct gdt_ptr gdtr;

/* GDT layout:
 *   [0] null
 *   [1] kernel code (ring0)
 *   [2] kernel data (ring0)
 *   [3] user code (ring3) - reserved for future userspace
 *   [4] user data (ring3) - reserved for future userspace
 *   [5] TSS (16-byte, system descriptor)
 */
#define GDT_NULL    0
#define GDT_KCODE   1
#define GDT_KDATA   2
#define GDT_UCODE   3
#define GDT_UDATA   4
#define GDT_TSS     5

#define GDT_TSS_SEL ((GDT_TSS) << 3)

static void gdt_set_entry(int i, uint32_t base, uint32_t limit, uint8_t access, uint8_t gran) {
    gdt[i].limit_low   = (uint16_t)(limit & 0xFFFF);
    gdt[i].base_low    = (uint16_t)(base & 0xFFFF);
    gdt[i].base_mid    = (uint8_t)((base >> 16) & 0xFF);
    gdt[i].access      = access;
    gdt[i].granularity = (uint8_t)(((limit >> 16) & 0x0F) | (gran & 0xF0));
    gdt[i].base_high   = (uint8_t)((base >> 24) & 0xFF);
}

static void gdt_load_tss(void) {
    /* TSS descriptor is two GDT entries wide. We packed it as one 8-byte
     * struct; the asm loader treats GDT_TSS as a 16-byte system descriptor. */
}

extern void x86_load_gdt(uint64_t gdtr_ptr);
extern void x86_load_tr(uint16_t sel);

void gdt_init(void) {
    /* Compute the TSS base/limit. */
    uint64_t tss_base = (uint64_t)&tss;
    uint32_t tss_limit = sizeof(tss) - 1;

    gdt_set_entry(GDT_NULL,  0, 0, 0, 0);
    /* Kernel code: base=0, limit=0xFFFFF, gran=0xA0 (32-bit protected,
     * 4K granularity), access=0x9A (present, ring0, code, executable,
     * readable). For long mode the L bit is set via granularity 0xA0. */
    gdt_set_entry(GDT_KCODE, 0, 0xFFFFF, 0x9A, 0xA0);
    gdt_set_entry(GDT_KDATA, 0, 0xFFFFF, 0x92, 0xC0);
    gdt_set_entry(GDT_UCODE, 0, 0xFFFFF, 0xFA, 0xA0);
    gdt_set_entry(GDT_UDATA, 0, 0xFFFFF, 0xF2, 0xC0);

    /* TSS entry — split across two 8-byte slots. */
    gdt[GDT_TSS].limit_low   = (uint16_t)(tss_limit & 0xFFFF);
    gdt[GDT_TSS].base_low    = (uint16_t)(tss_base & 0xFFFF);
    gdt[GDT_TSS].base_mid    = (uint8_t)((tss_base >> 16) & 0xFF);
    gdt[GDT_TSS].access      = 0x89;  /* present, ring0, TSS64 busy */
    gdt[GDT_TSS].granularity = (uint8_t)(((tss_limit >> 16) & 0x0F) | 0x00);
    gdt[GDT_TSS].base_high   = (uint8_t)((tss_base >> 24) & 0xFF);
    /* Second 8 bytes hold the high 32 bits of the TSS base. */
    gdt[GDT_TSS + 1].limit_low = (uint16_t)((tss_base >> 32) & 0xFFFF);
    gdt[GDT_TSS + 1].base_low  = (uint16_t)((tss_base >> 48) & 0xFFFF);
    gdt[GDT_TSS + 1].base_mid  = 0;
    gdt[GDT_TSS + 1].access    = 0;
    gdt[GDT_TSS + 1].granularity = 0;
    gdt[GDT_TSS + 1].base_high = 0;

    memset(&tss, 0, sizeof(tss));
    tss.iomap_base = sizeof(tss);
    gdt_load_tss();

    gdtr.limit = sizeof(gdt) - 1;
    gdtr.base  = (uint64_t)&gdt;
    x86_load_gdt((uint64_t)&gdtr);
    x86_load_tr(GDT_TSS_SEL);

    /* Reload segment registers to flush stale state. */
    uint16_t kdata_sel = (uint16_t)(GDT_KDATA << 3);
    asm volatile (
        "mov %0, %%ds\n"
        "mov %0, %%es\n"
        "mov %0, %%ss\n"
        "mov %0, %%fs\n"
        "mov %0, %%gs\n"
        :
        : "r" (kdata_sel)
        : "memory"
    );
    /* Reload CS via a far return. Push the 64-bit code selector (zero-
     * extended) then the return RIP, then lretq. */
    uint64_t kcode_sel = (uint64_t)(GDT_KCODE << 3);
    asm volatile (
        "pushq %0\n"
        "leaq 1f(%%rip), %%rax\n"
        "pushq %%rax\n"
        "lretq\n"
        "1:\n"
        :
        : "r" (kcode_sel)
        : "rax", "memory"
    );
}

/* -------- IDT -------- */

static struct idt_entry idt[X86_IDT_ENTRIES] __attribute__((aligned(16)));
static struct idt_ptr idtr;

/* ISR stubs declared in isr_stub.S. There is one per vector. */
extern void isr_stub_0(void);
extern void isr_stub_1(void);
extern void isr_stub_2(void);
extern void isr_stub_3(void);
extern void isr_stub_4(void);
extern void isr_stub_5(void);
extern void isr_stub_6(void);
extern void isr_stub_7(void);
extern void isr_stub_8(void);
extern void isr_stub_9(void);
extern void isr_stub_10(void);
extern void isr_stub_11(void);
extern void isr_stub_12(void);
extern void isr_stub_13(void);
extern void isr_stub_14(void);
extern void isr_stub_15(void);
extern void isr_stub_16(void);
extern void isr_stub_17(void);
extern void isr_stub_18(void);
extern void isr_stub_19(void);
extern void isr_stub_20(void);
extern void isr_stub_21(void);
extern void isr_stub_22(void);
extern void isr_stub_23(void);
extern void isr_stub_24(void);
extern void isr_stub_25(void);
extern void isr_stub_26(void);
extern void isr_stub_27(void);
extern void isr_stub_28(void);
extern void isr_stub_29(void);
extern void isr_stub_30(void);
extern void isr_stub_31(void);
/* IRQ stubs 32..47. */
extern void isr_stub_32(void); extern void isr_stub_33(void); extern void isr_stub_34(void);
extern void isr_stub_35(void); extern void isr_stub_36(void); extern void isr_stub_37(void);
extern void isr_stub_38(void); extern void isr_stub_39(void); extern void isr_stub_40(void);
extern void isr_stub_41(void); extern void isr_stub_42(void); extern void isr_stub_43(void);
extern void isr_stub_44(void); extern void isr_stub_45(void); extern void isr_stub_46(void);
extern void isr_stub_47(void);
/* Stubs 48..255 are generated by a macro in isr_stub.S. We declare the
 * table so we can index it. */
extern void (*isr_stub_table[])(void);

static void idt_set_gate(int i, uint64_t base, uint16_t sel, uint8_t flags, uint8_t ist) {
    idt[i].base_low  = (uint16_t)(base & 0xFFFF);
    idt[i].base_mid  = (uint16_t)((base >> 16) & 0xFFFF);
    idt[i].base_high = (uint32_t)((base >> 32) & 0xFFFFFFFF);
    idt[i].selector  = sel;
    idt[i].ist       = ist;
    idt[i].flags     = flags;
    idt[i].zero      = 0;
}

extern void x86_load_idt(uint64_t idtr_ptr);

void idt_load(void) {
    idtr.limit = sizeof(idt) - 1;
    idtr.base  = (uint64_t)&idt;
    x86_load_idt((uint64_t)&idtr);
}

void idt_init(void) {
    memset(idt, 0, sizeof(idt));

    /* CPU exceptions 0..31. */
    static void (*excp_stubs[32])(void) = {
        isr_stub_0, isr_stub_1, isr_stub_2,  isr_stub_3,  isr_stub_4,  isr_stub_5,  isr_stub_6,  isr_stub_7,
        isr_stub_8, isr_stub_9, isr_stub_10, isr_stub_11, isr_stub_12, isr_stub_13, isr_stub_14, isr_stub_15,
        isr_stub_16,isr_stub_17,isr_stub_18, isr_stub_19, isr_stub_20, isr_stub_21, isr_stub_22, isr_stub_23,
        isr_stub_24,isr_stub_25,isr_stub_26, isr_stub_27, isr_stub_28, isr_stub_29, isr_stub_30, isr_stub_31,
    };
    for (int i = 0; i < 32; i++) {
        uint8_t ist = 0;
        /* Give #DF (double fault, vector 8) its own IST entry so it
         * can recover from a kernel stack overflow. */
        if (i == 8) ist = 1;
        idt_set_gate(i, (uint64_t)excp_stubs[i], (GDT_KCODE << 3),
                     IDT_PRESENT | IDT_TYPE_INTERRUPT | IDT_RING0, ist);
    }

    /* IRQ stubs 32..47. */
    void *irq_stubs[16] = {
        isr_stub_32, isr_stub_33, isr_stub_34, isr_stub_35,
        isr_stub_36, isr_stub_37, isr_stub_38, isr_stub_39,
        isr_stub_40, isr_stub_41, isr_stub_42, isr_stub_43,
        isr_stub_44, isr_stub_45, isr_stub_46, isr_stub_47,
    };
    for (int i = 0; i < 16; i++) {
        idt_set_gate(32 + i, (uint64_t)irq_stubs[i], (GDT_KCODE << 3),
                     IDT_PRESENT | IDT_TYPE_INTERRUPT | IDT_RING0, 0);
    }

    /* Fill the remaining entries (48..255) from the asm stub table. */
    for (int i = 48; i < X86_IDT_ENTRIES; i++) {
        idt_set_gate(i, (uint64_t)isr_stub_table[i - 48], (GDT_KCODE << 3),
                     IDT_PRESENT | IDT_TYPE_INTERRUPT | IDT_RING0, 0);
    }

    idt_load();
}

/* -------- 8259 PIC -------- */

#define PIC1_CMD   0x20
#define PIC1_DATA  0x21
#define PIC2_CMD   0xA0
#define PIC2_DATA  0xA1

#define PIC_EOI    0x20
#define PIC_ICW1_ICW4  0x11
#define PIC_ICW4_8086  0x01

void pic_remap(int offset1, int offset2) {
    /* Save masks. */
    uint8_t m1 = inb(PIC1_DATA);
    uint8_t m2 = inb(PIC2_DATA);

    outb(PIC1_CMD, PIC_ICW1_ICW4); io_wait();
    outb(PIC2_CMD, PIC_ICW1_ICW4); io_wait();
    outb(PIC1_DATA, (uint8_t)offset1); io_wait();
    outb(PIC2_DATA, (uint8_t)offset2); io_wait();
    outb(PIC1_DATA, 4);  io_wait();  /* slave on IR2 */
    outb(PIC2_DATA, 2);  io_wait();  /* cascade identity */
    outb(PIC1_DATA, PIC_ICW4_8086); io_wait();
    outb(PIC2_DATA, PIC_ICW4_8086); io_wait();

    /* Restore masks. */
    outb(PIC1_DATA, m1);
    outb(PIC2_DATA, m2);
}

void pic_eoi(uint8_t irq) {
    if (irq >= 8) outb(PIC2_CMD, PIC_EOI);
    outb(PIC1_CMD, PIC_EOI);
}

void pic_mask_all(void) {
    outb(PIC1_DATA, 0xFF);
    outb(PIC2_DATA, 0xFF);
}

void pic_mask(uint8_t irq) {
    uint16_t port = irq < 8 ? PIC1_DATA : PIC2_DATA;
    uint8_t  bit  = irq < 8 ? (uint8_t)(1u << irq) : (uint8_t)(1u << (irq - 8));
    uint8_t  cur  = inb(port);
    outb(port, cur | bit);
}

void pic_unmask(uint8_t irq) {
    uint16_t port = irq < 8 ? PIC1_DATA : PIC2_DATA;
    uint8_t  bit  = irq < 8 ? (uint8_t)(1u << irq) : (uint8_t)(1u << (irq - 8));
    uint8_t  cur  = inb(port);
    outb(port, cur & ~bit);
}
