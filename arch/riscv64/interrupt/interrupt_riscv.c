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
 * riscv64 backend of the interrupt subsystem.
 *
 * We run in S-mode. The trap vector (stvec) is set to direct mode
 * pointing at riscv64_trap_entry (trap_entry.as). The trampoline saves
 * all GP registers + scause/stval/sepc/sstatus and calls
 * riscv64_trap_handler().
 *
 * IRQ masking is via the SIE bit in sstatus:
 *   - interrupt_enable()  -> set SIE
 *   - interrupt_disable() -> clear SIE
 *
 * External interrupts (cause 9) come from the PLIC; we claim the IRQ,
 * dispatch it, then complete it. Other interrupt causes (timer, IPI)
 * and all exception causes are routed to the shared dispatcher, which
 * panics on exceptions.
 */

#include <stdint.h>
#include "interrupt/trap.h"
#include "interrupt/plic.h"
#include "kernel/interrupt/interrupt.h"
#include "kernel/msg/printk.h"
#include "kernel/msg/logk.h"
#include "kernel/msg/panic.h"

/* Defined in trap_entry.as. */
extern void riscv64_trap_entry(void);

void riscv64_trap_handler(struct riscv64_trap_frame *frame) {
    uint64_t cause = frame->scause;

    if (cause & RISCV_SCAUSE_IRQ) {
        uint64_t code = cause & RISCV_SCAUSE_CODE_MASK;
        if (code == RISCV_INT_S_EXTERNAL) {
            uint32_t irq = plic_claim();
            if (irq == PLIC_SPURIOUS) {
                /* Spurious; nothing to complete. */
                return;
            }
            interrupt_dispatch(irq, frame->scause);
            return;
        }
        if (code == RISCV_INT_S_SOFTWARE) {
            /* S-mode software interrupt — used for IPIs in future. */
            printk("RISCV: S-mode software interrupt (unhandled)\n");
            return;
        }
        if (code == RISCV_INT_S_TIMER) {
            /* S-mode timer interrupt — clear via SBI timer in future. */
            printk("RISCV: S-mode timer interrupt (unhandled)\n");
            return;
        }
        printk("RISCV: unknown interrupt cause %u\n", (unsigned)code);
        return;
    }

    /* Synchronous exception. Synthesize a vector < 32 so the shared
     * dispatcher treats it as a CPU exception and panics. */
    uint64_t code = cause & RISCV_SCAUSE_CODE_MASK;
    uint32_t vector = (uint32_t)code;
    if (vector >= 32) vector = 31;
    interrupt_dispatch(vector, frame->stval);
    panic();
}

/* -------- sstatus-based masking -------- */

static inline uint64_t read_sstatus(void) {
    uint64_t v;
    asm volatile("csrr %0, sstatus" : "=r"(v));
    return v;
}

static inline void write_sstatus(uint64_t v) {
    asm volatile("csrw sstatus, %0" : : "r"(v) : "memory");
}

void interrupt_enable(void) {
    /* Set SIE. */
    asm volatile("csrs sstatus, %0" : : "r"(RISCV_SSTATUS_SIE) : "memory");
}

void interrupt_disable(void) {
    /* Clear SIE. */
    asm volatile("csrc sstatus, %0" : : "r"(RISCV_SSTATUS_SIE) : "memory");
}

bool interrupt_are_enabled(void) {
    return (read_sstatus() & RISCV_SSTATUS_SIE) != 0;
}

void interrupt_eoi(uint32_t vector) {
    plic_complete(vector);
}

void interrupt_init(void) {
    /* Mask all interrupts during init. */
    interrupt_disable();

    /* Disable supervisor external interrupts in sie. */
    asm volatile("csrw sie, zero" ::: "memory");

    /* Install the trap vector (direct mode: bits[1:0] = 0). */
    uint64_t tv = (uint64_t)&riscv64_trap_entry;
    asm volatile("csrw stvec, %0" : : "r"(tv) : "memory");

    /* Bring up the PLIC. */
    if (!plic_init()) {
        logk(KERN_ERR "IRQ: PLIC init failed — interrupts will not be delivered\n");
        return;
    }

    /* Enable supervisor external interrupts in sie (bit 9). */
    asm volatile("csrs sie, %0" : : "r"(1ull << 9) : "memory");

    logk(KERN_INFO "IRQ: riscv64 stvec installed at %lX\n", (uint64_t)tv);
}
