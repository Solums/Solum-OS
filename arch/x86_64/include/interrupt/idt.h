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

#ifndef X86_64_INTERRUPT_H
#define X86_64_INTERRUPT_H

#include <stdint.h>
#include <stdbool.h>

/* Number of IDT entries. 256 is the architectural maximum. */
#define X86_IDT_ENTRIES 256

/* IRQ base vectors after PIC remap (master IRQ0..7 -> 32..39,
 * slave IRQ8..15 -> 40..47). */
#define X86_IRQ0_VECTOR  32
#define X86_IRQ8_VECTOR  40
#define X86_SPURIOUS_IRQ 7

/* IDT gate types. */
#define IDT_TYPE_INTERRUPT 0xE
#define IDT_TYPE_TRAP      0xF

/* Privilege levels. */
#define IDT_RING0 0
#define IDT_RING3 3

/* Present bit. */
#define IDT_PRESENT 0x80

/* IDT entry (16-byte gate descriptor). */
struct idt_entry {
    uint16_t base_low;
    uint16_t selector;
    uint8_t  ist;
    uint8_t  flags;
    uint16_t base_mid;
    uint32_t base_high;
    uint32_t zero;
} __attribute__((packed));

struct idt_ptr {
    uint16_t limit;
    uint64_t base;
} __attribute__((packed));

/* GDT entries (8-byte segment descriptors). */
struct gdt_entry {
    uint16_t limit_low;
    uint16_t base_low;
    uint8_t  base_mid;
    uint8_t  access;
    uint8_t  granularity;
    uint8_t  base_high;
} __attribute__((packed));

struct gdt_ptr {
    uint16_t limit;
    uint64_t base;
} __attribute__((packed));

/* TSS structure for IST (Interrupt Stack Table) support. */
struct tss_entry {
    uint32_t reserved0;
    uint32_t rsp0_low;
    uint32_t rsp0_high;
    uint32_t rsp1_low;
    uint32_t rsp1_high;
    uint32_t rsp2_low;
    uint32_t rsp2_high;
    uint32_t reserved1;
    uint32_t reserved2;
    uint32_t ist1_low;
    uint32_t ist1_high;
    uint32_t ist2_low;
    uint32_t ist2_high;
    uint32_t ist3_low;
    uint32_t ist3_high;
    uint32_t ist4_low;
    uint32_t ist4_high;
    uint32_t ist5_low;
    uint32_t ist5_high;
    uint32_t ist6_low;
    uint32_t ist6_high;
    uint32_t ist7_low;
    uint32_t ist7_high;
    uint32_t reserved3;
    uint32_t reserved4;
    uint16_t reserved5;
    uint16_t iomap_base;
} __attribute__((packed));

/* Interrupt frame saved by the asm trampolines. Order matters and
 * matches the push order in isr_stub.S. */
struct interrupt_frame {
    uint64_t r15, r14, r13, r12, r11, r10, r9, r8;
    uint64_t rdi, rsi, rbp, rdx, rcx, rbx, rax;
    uint64_t int_no, error_code;
    uint64_t rip, cs, rflags, rsp, ss;
} __attribute__((packed));

/* Public entry points (used by the dispatch layer). */
void idt_init(void);
void idt_load(void);
void gdt_init(void);

/* Enable CPU security features (UMIP/SMEP/SMAP/PCIDE/OSXSAVE) and FPU. */
void x86_enable_cpu_features(void);

/* The asm trampolines call this; defined in interrupt.c. */
void isr_handler_c(struct interrupt_frame *frame);

/* PIC (8259) helpers. */
void pic_remap(int offset1, int offset2);
void pic_eoi(uint8_t irq);
void pic_mask_all(void);
void pic_mask(uint8_t irq);
void pic_unmask(uint8_t irq);

#endif
