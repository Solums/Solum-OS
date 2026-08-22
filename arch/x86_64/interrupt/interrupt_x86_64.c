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

#include <stdint.h>
#include "interrupt/idt.h"
#include "interrupt/apic.h"
#include "drivers/port/port.h"
#include "kernel/interrupt/interrupt.h"
#include "kernel/msg/printk.h"
#include "kernel/msg/logk.h"

extern void io_wait(void);

void isr_handler_c(struct interrupt_frame *frame) {
    if (frame->int_no < 32) {
        uint64_t cr2;
        __asm__ volatile ("mov %%cr2, %0" : "=r"(cr2));
        logk(KERN_EMERG "EXCEPTION: vec=%llu err=%lX CR2=%lX\n",
             frame->int_no, frame->error_code, cr2);
        logk(KERN_EMERG "  RIP=%lX RSP=%lX RFLAGS=%lX\n",
             frame->rip, frame->rsp, frame->rflags);
        logk(KERN_EMERG "  CS=%lX SS=%lX\n", frame->cs, frame->ss);
        logk(KERN_EMERG "  RAX=%lX RBX=%lX RCX=%lX RDX=%lX\n",
             frame->rax, frame->rbx, frame->rcx, frame->rdx);
        logk(KERN_EMERG "  RSI=%lX RDI=%lX RBP=%lX R8=%lX\n",
             frame->rsi, frame->rdi, frame->rbp, frame->r8);
        logk(KERN_EMERG "  R9=%lX R10=%lX R11=%lX R12=%lX\n",
             frame->r9, frame->r10, frame->r11, frame->r12);
        logk(KERN_EMERG "  R13=%lX R14=%lX R15=%lX\n",
             frame->r13, frame->r14, frame->r15);
    }
    interrupt_dispatch((uint32_t)frame->int_no, frame->error_code);
}

/* IMCR (Interrupt Mode Configuration Register) at port 0x22/0x23.
 * Writing 0x70 to index 0x22 and 0x01 to data 0x23 disconnects the
 * 8259 PIC from the CPU's INTR line and routes all interrupts through
 * the LAPIC/IOAPIC instead. This is the proper way to switch from
 * PIC mode to APIC mode on modern x86 systems (including QEMU). */
static void pic_disconnect(void) {
    /* Mask all PIC interrupts first. */
    outb(0x21, 0xFF);
    outb(0xA1, 0xFF);

    /* Remap PIC to high vectors (0xE0-0xEF) so if any do leak through,
     * they don't conflict with our IDT entries. */
    outb(0x20, 0x11); io_wait();
    outb(0xA0, 0x11); io_wait();
    outb(0x21, 0xE0); io_wait();
    outb(0xA1, 0xE8); io_wait();
    outb(0x21, 4);    io_wait();
    outb(0xA1, 2);    io_wait();
    outb(0x21, 1);    io_wait();
    outb(0xA1, 1);    io_wait();
    outb(0x21, 0xFF);
    outb(0xA1, 0xFF);

    /* Use IMCR to disconnect the PIC from the CPU. */
    outb(0x22, 0x70);
    outb(0x23, 0x01);
}

void interrupt_init(void) {
    gdt_init();
    x86_enable_cpu_features();

    /* Disconnect the 8259 PIC from the CPU and switch to APIC mode. */
    pic_disconnect();

    /* Install and load the IDT. */
    idt_init();

    /* Bring up the LAPIC. */
    lapic_init();

    /* Bring up the IOAPIC. */
    ioapic_init();

    logk(KERN_INFO "IRQ: x86_64 LAPIC+IOAPIC mode, IDT loaded (256 vectors)\n");
}

void interrupt_eoi(uint32_t vector) {
    if (vector < 32) {
        return;
    }
    lapic_eoi();
}
