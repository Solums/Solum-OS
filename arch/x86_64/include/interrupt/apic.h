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

#ifndef APIC_H
#define APIC_H

#include <stdint.h>
#include <stdbool.h>

/* Initialize the Local APIC (LAPIC). Finds the LAPIC MMIO base from
 * the IA32_APIC_BASE MSR, enables it, and sets up the spurious
 * interrupt vector register. Must be called after interrupt_init(). */
void lapic_init(void);

/* Send an End-Of-Interrupt to the LAPIC. Called after handling any
 * interrupt delivered through the LAPIC (IOAPIC-routed IRQs, IPIs,
 * spurious, etc.). CPU exceptions (vectors < 32) do not need EOI. */
void lapic_eoi(void);

/* Return the LAPIC ID of the current CPU. */
uint32_t lapic_get_id(void);

/* Initialize the I/O APIC. Routes ISA IRQs 0-15 to vectors 32-47 so
 * legacy device assignments (IRQ0=timer, IRQ1=keyboard, etc.) stay
 * the same as with the 8259 PIC. */
void ioapic_init(void);

/* Mask/unmask an IRQ at the IOAPIC level. `irq` is the ISA IRQ number
 * (0-15 for legacy, can be higher for PCI GSIs). */
void ioapic_mask(uint32_t irq);
void ioapic_unmask(uint32_t irq);

/* LAPIC timer: a per-CPU timer that delivers interrupts at vector 32.
 * `lapic_timer_init(freq)` calibrates and starts the timer at `freq`
 * Hz. The interrupt handler calls `lapic_eoi()` and the scheduler. */
void lapic_timer_init(uint32_t freq);

#endif /* APIC_H */
