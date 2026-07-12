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
 * Architecture-independent interrupt subsystem.
 *
 * Each backend (x86_64 IDT, aarch64 VBAR+GIC, riscv64 stvec+PLIC)
 * implements the same surface:
 *
 *   - interrupt_init()       : set up tables/controllers, called once
 *   - interrupt_enable()     : unmask IRQ delivery on the current CPU
 *   - interrupt_disable()    : mask IRQ delivery on the current CPU
 *   - interrupt_register(n, fn, ctx)
 *                            : bind a handler to IRQ number `n`
 *   - interrupt_eoi(n)       : signal end-of-interrupt to the controller
 *
 * IRQ numbers are normalised:
 *   - x86_64   : 0..31 = CPU exceptions, 32..47 = legacy PIC IRQs,
 *                48+  = I/O APIC GSI space.
 *   - aarch64  : GIC IRQ number (PPI starts at 16, SPI at 32).
 *   - riscv64  : PLIC source ID (0 = invalid, 1..max).
 *
 * A handler returns IRQ_HANDLED or IRQ_NONE to support chained
 * dispatch in the future.
 */

#ifndef INTERRUPT_H
#define INTERRUPT_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define IRQ_HANDLED 0
#define IRQ_NONE    1

#define IRQ_MAX_HANDLERS 256

typedef int (*irq_handler_t)(void *ctx);

struct irq_slot {
    irq_handler_t handler;
    void         *ctx;
    bool          registered;
};

/**
 * interrupt_init - bring up the interrupt subsystem on the current CPU.
 * On x86_64 this loads the IDT; on aarch64 it sets VBAR_EL1 and probes
 * the GIC; on riscv64 it sets stvec and initialises the PLIC.
 */
void interrupt_init(void);

/**
 * interrupt_register - bind `handler` to IRQ `vector`. The handler is
 * invoked with `ctx` as its sole argument. Replaces any prior handler
 * for the same vector. Returns 0 on success, -1 if `vector` is out of
 * range.
 */
int interrupt_register(uint32_t vector, irq_handler_t handler, void *ctx);

/**
 * interrupt_unregister - clear the handler for `vector`.
 */
void interrupt_unregister(uint32_t vector);

/**
 * interrupt_enable / interrupt_disable - per-CPU IRQ unmask/mask. These
 * are not nesting-aware; callers that need to nest must save/restore
 * the prior state themselves.
 */
void interrupt_enable(void);
void interrupt_disable(void);

/**
 * interrupt_eoi - signal end-of-interrupt to the controller for `vector`.
 * Must be called by the dispatch trampoline after a handler runs.
 */
void interrupt_eoi(uint32_t vector);

/**
 * interrupt_are_enabled - returns true if IRQ delivery is currently
 * unmasked on this CPU.
 */
bool interrupt_are_enabled(void);

/**
 * interrupt_dispatch - arch-agnostic dispatcher called by the asm
 * trampolines. Looks up the handler for `vector`, invokes it, then
 * calls interrupt_eoi(vector). If no handler is registered, logs a
 * spurious-IRQ notice.
 */
void interrupt_dispatch(uint32_t vector, uint64_t error_code);

/**
 * interrupt_dump_exception - print a human-readable description of a
 * CPU exception (fault / abort). Called by the exception trampolines.
 */
void interrupt_dump_exception(uint32_t vector, uint64_t error_code);

/* Common handler table (shared by all backends). */
extern struct irq_slot irq_handlers[IRQ_MAX_HANDLERS];

#endif
