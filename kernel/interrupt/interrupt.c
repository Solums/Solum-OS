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

#include "kernel/interrupt/interrupt.h"
#include "kernel/msg/printk.h"
#include "kernel/msg/panic.h"
#include "arch.h"

struct irq_slot irq_handlers[IRQ_MAX_HANDLERS];

int interrupt_register(uint32_t vector, irq_handler_t handler, void *ctx) {
    if (vector >= IRQ_MAX_HANDLERS) return -1;
    irq_handlers[vector].handler = handler;
    irq_handlers[vector].ctx = ctx;
    irq_handlers[vector].registered = (handler != NULL);
    return 0;
}

void interrupt_unregister(uint32_t vector) {
    if (vector >= IRQ_MAX_HANDLERS) return;
    irq_handlers[vector].handler = NULL;
    irq_handlers[vector].ctx = NULL;
    irq_handlers[vector].registered = false;
}

void interrupt_dispatch(uint32_t vector, uint64_t error_code) {
    /* CPU exceptions (vector < 32) are fatal for now — the trampoline
     * will have already dumped the context. */
    if (vector < 32) {
        interrupt_dump_exception(vector, error_code);
        panic();
    }

    if (vector >= IRQ_MAX_HANDLERS) {
        printk("IRQ: out-of-range vector %u\n", vector);
        return;
    }

    if (irq_handlers[vector].registered && irq_handlers[vector].handler) {
        int r = irq_handlers[vector].handler(irq_handlers[vector].ctx);
        if (r == IRQ_NONE) {
            /* fallthrough to EOI */
        }
    } else {
        static uint32_t spurious_count = 0;
        spurious_count++;
        if (spurious_count < 8) {
            printk("IRQ: spurious vector %u (error_code=%lX)\n", vector, error_code);
        }
    }

    interrupt_eoi(vector);
}

void interrupt_dump_exception(uint32_t vector, uint64_t error_code) {
#if defined(__x86_64__)
    static const char *x86_excp_names[32] = {
        "#DE Divide Error",        "#DB Debug",                "NMI Interrupt",         "#BP Breakpoint",
        "#OF Overflow",            "#BR BOUND Range Exceeded", "#UD Invalid Opcode",    "#NM Device Not Available",
        "#DF Double Fault",        "Coprocessor Segment Overrun","#TS Invalid TSS",      "#NP Segment Not Present",
        "#SS Stack Fault",         "#GP General Protection",   "#PF Page Fault",        "Reserved",
        "#MF x87 FPU Error",       "#AC Alignment Check",      "#MC Machine Check",     "#XF SIMD Exception",
        "Reserved","Reserved","Reserved","Reserved","Reserved","Reserved","Reserved","Reserved","Reserved","Reserved","Reserved","Reserved"
    };
    const char *name = (vector < 32) ? x86_excp_names[vector] : "Unknown";
    printk("\n--- CPU EXCEPTION ---\n");
    printk("  Vector: %u (%s)\n", vector, name);
    printk("  Error code: %lX\n", error_code);
#elif defined(__aarch64__)
    printk("\n--- AARCH64 EXCEPTION ---\n");
    printk("  Syndrome/ESR: %lX\n", error_code);
    printk("  Vector: %u\n", vector);
#elif defined(__riscv)
    printk("\n--- RISCV EXCEPTION ---\n");
    printk("  Cause: %lX\n", error_code);
    printk("  Vector: %u\n", vector);
#else
    printk("\n--- EXCEPTION ---\n");
    printk("  Vector: %u  Error: %lX\n", vector, error_code);
#endif
}
