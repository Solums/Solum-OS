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

#ifndef RISCV64_PLIC_H
#define RISCV64_PLIC_H

#include <stdint.h>
#include <stdbool.h>

#define PLIC_SPURIOUS 0

/* Initialise the PLIC. Looks up the PLIC node in the device tree
 * (compatible = "riscv,plic0" or "sifive,plic-1.0.0") and configures
 * it for the boot hart. Returns true on success. */
bool plic_init(void);

/* Enable/disable an interrupt source on the boot hart. */
void plic_enable_irq(uint32_t irq);
void plic_disable_irq(uint32_t irq);

/* Set the priority of an interrupt source (0 = disabled, 1 = lowest,
 * 7 = highest). */
void plic_set_priority(uint32_t irq, uint32_t priority);

/* Read the next pending interrupt for the boot hart. Returns
 * PLIC_SPURIOUS (0) if none. */
uint32_t plic_claim(void);

/* Complete handling of an interrupt. */
void plic_complete(uint32_t irq);

#endif
