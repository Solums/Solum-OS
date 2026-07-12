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
 * x86_64 backend of the interrupt subsystem.
 *
 * Wires GDT -> IDT -> PIC together. The asm trampolines in isr_stub.as
 * push the saved register set and the vector number, then call
 * isr_handler_c(). This function extracts the vector and error code
 * and forwards them to the architecture-independent dispatcher
 * interrupt_dispatch().
 *
 * IRQ numbers exposed to drivers are the IDT vectors themselves (32..47
 * for legacy PIC IRQs after remap), so eoi() converts back to a PIC
 * IRQ line for the 8259 end-of-interrupt.
 */

#include <stdint.h>
#include "interrupt/idt.h"
#include "drivers/port/port.h"
#include "kernel/interrupt/interrupt.h"
#include "kernel/msg/printk.h"
#include "kernel/msg/logk.h"

/* Defined in asm_helpers.as */
extern void io_wait(void);

void isr_handler_c(struct interrupt_frame *frame) {
    /* For CPU exceptions, dump full context before dispatching. */
    if (frame->int_no < 32) {
        /* Read CR2 (page-fault linear address) inline. */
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
        /* Print syscall debug info. */
        extern volatile uint64_t debug_frame_addr;
        extern volatile uint64_t debug_saved_r9;
        logk(KERN_EMERG "  [last syscall frame=%lX saved_r9=%lX]\n",
             debug_frame_addr, debug_saved_r9);
    }
    interrupt_dispatch((uint32_t)frame->int_no, frame->error_code);
}

void interrupt_init(void) {
    /* Bring up the GDT first so the TSS/IST is in place before any
     * exception can land. */
    gdt_init();

    /* Enable UMIP/SMEP/SMAP/PCIDE and FPU before we install the IDT,
     * so a #NM from an unexpected FPU instruction doesn't slip through
     * the empty IDT window. */
    x86_enable_cpu_features();

    /* Mask everything on the PIC before installing handlers. */
    pic_mask_all();
    /* Remap master IRQs to 32..39 and slave IRQs to 40..47. */
    pic_remap(X86_IRQ0_VECTOR, X86_IRQ8_VECTOR);
    /* Mask everything again — pic_remap restored the prior masks, but
     * we want a known-clean state. */
    pic_mask_all();

    /* Install and load the IDT. */
    idt_init();

    /* Unmask the spurious-IRQ line (IRQ7) so the PIC stays stable if
     * it fires a spurious interrupt. */
    pic_unmask(X86_SPURIOUS_IRQ);

    logk(KERN_INFO "IRQ: x86_64 IDT loaded (256 vectors), PIC remapped to %d..%d\n",
           X86_IRQ0_VECTOR, X86_IRQ8_VECTOR + 7);
}

void interrupt_eoi(uint32_t vector) {
    if (vector < 32) {
        /* CPU exception — nothing to EOI to the PIC. */
        return;
    }
    if (vector < 48) {
        pic_eoi((uint8_t)(vector - X86_IRQ0_VECTOR));
        return;
    }
    /* Higher vectors belong to the I/O APIC space; the I/O APIC driver
     * would EOI them via the local APIC. Not yet wired up. */
}
