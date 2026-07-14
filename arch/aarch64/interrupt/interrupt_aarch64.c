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
#include "interrupt/vbar.h"
#include "interrupt/gic.h"
#include "kernel/interrupt/interrupt.h"
#include "kernel/syscall/syscall.h"
#include "kernel/msg/printk.h"
#include "kernel/msg/logk.h"
#include "kernel/msg/panic.h"

extern void *aarch64_vector_table;

#define EC_SVC_AA64    0x15

static inline bool vector_class_is_irq(uint64_t cls) {
    return (cls & 1) == 1;
}

void aarch64_exception_handler(struct aarch64_exception_frame *frame) {
    uint64_t cls = frame->vector_class;

    if (vector_class_is_irq(cls)) {
        uint32_t irq = gic_acknowledge();
        if (irq >= 1020) return;
        interrupt_dispatch(irq, frame->esr_el1);
        return;
    }

    if ((cls & 3) == 3) {
        printk("AARCH64: SError, ESR=%lX FAR=%lX\n", frame->esr_el1, frame->far_el1);
        panic();
    }

    uint32_t ec = (uint32_t)(frame->esr_el1 >> 26) & 0x3F;

    /* SVC = syscall. aarch64 convention: x8=nr, x0..x5=args, x0=ret. */
    if (ec == EC_SVC_AA64) {
        struct syscall_frame sf;
        sf.args[0] = frame->x0;
        sf.args[1] = frame->x1;
        sf.args[2] = frame->x2;
        sf.args[3] = frame->x3;
        sf.args[4] = frame->x4;
        sf.args[5] = frame->x5;
        sf.nr = frame->x8;
        sf.arch_frame = frame;
        int64_t ret = syscall_dispatch(sf.nr, &sf);
        frame->x0 = (uint64_t)ret;
        return;
    }

    uint32_t vector = ec;
    if (vector >= 32) vector = 31;
    interrupt_dispatch(vector, frame->esr_el1);
    panic();
}

/* -------- DAIF control -------- */

/* DAIF register bits (in PSTATE):
 *   bit 6 = D (Debug exception mask)
 *   bit 7 = A (SError mask)
 *   bit 8 = I (IRQ mask)   <- we toggle this
 *   bit 9 = F (FIQ mask)
 * daifclr / daifset take a 4-bit immediate where bit 0..3 correspond
 * to D, A, I, F respectively.
 */
#define DAIF_IRQ_BIT 0x4u   /* bit 2 in daifclr/daifset = I bit in DAIF */

void interrupt_enable(void) {
    asm volatile("msr daifclr, %0" : : "i"(DAIF_IRQ_BIT) : "memory");
}

void interrupt_disable(void) {
    asm volatile("msr daifset, %0" : : "i"(DAIF_IRQ_BIT) : "memory");
}

bool interrupt_are_enabled(void) {
    uint64_t v;
    asm volatile("mrs %0, daif" : "=r"(v));
    /* IRQs are enabled when the I bit (bit 8) is clear. */
    return (v & (1ull << 8)) == 0;
}

void interrupt_eoi(uint32_t vector) {
    /* Forward to the GIC. The GIC expects the IRQ number that was
     * returned by IAR; that's the same `vector` we passed to the
     * dispatcher. */
    gic_eoi(vector);
}

void interrupt_init(void) {
    /* Install the vector table. */
    void *vbar = aarch64_get_vbar();
    asm volatile("msr vbar_el1, %0" : : "r"(vbar) : "memory");
    asm volatile("isb" ::: "memory");

    /* Mask IRQs during init. */
    interrupt_disable();

    /* Bring up the GIC. */
    if (!gic_init()) {
        logk(KERN_ERR "IRQ: GIC init failed — interrupts will not be delivered\n");
        return;
    }

    logk(KERN_INFO "IRQ: aarch64 VBAR_EL1 installed at %lX\n", (uint64_t)vbar);
}
