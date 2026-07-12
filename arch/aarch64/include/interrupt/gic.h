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

#ifndef AARCH64_GIC_H
#define AARCH64_GIC_H

#include <stdint.h>
#include <stdbool.h>

/* Maximum SPI interrupts supported by GICv2. */
#define GIC_MAX_IRQ 1020

/* GICv2 register offsets (relative to distributor/CPU-interface bases). */
#define GICD_CTLR        0x000
#define GICD_TYPER       0x004
#define GICD_ISENABLER   0x100
#define GICD_ICENABLER   0x180
#define GICD_ISPENDR     0x200
#define GICD_ICPENDR     0x280
#define GICD_ISACTIVER   0x300
#define GICD_ICACTIVER   0x380
#define GICD_IPRIORITYR  0x400
#define GICD_ITARGETSR   0x800
#define GICD_ICFGR       0xC00

#define GICC_CTLR        0x000
#define GICC_PMR         0x004
#define GICC_BPR         0x008
#define GICC_IAR         0x00C
#define GICC_EOIR        0x010
#define GICC_IIDR        0x0FC

/* Initialise the GIC. Looks up the GIC device node in the device tree
 * (compatible = "arm,gic-400" or "arm,cortex-a15-gic") and configures
 * the distributor + CPU interface. Returns true on success. */
bool gic_init(void);

/* Enable/disable a specific interrupt source. */
void gic_enable_irq(uint32_t irq);
void gic_disable_irq(uint32_t irq);

/* Set the priority of an interrupt (0 = highest, 0xFF = lowest). */
void gic_set_priority(uint32_t irq, uint8_t priority);

/* Mark the given interrupt as targeting CPU 0 (the only CPU we run on
 * for now). */
void gic_set_target(uint32_t irq, uint8_t cpu_mask);

/* Read the interrupt-acknowledge register; returns the IRQ number that
 * is currently pending, or 1023 (spurious) if none. */
uint32_t gic_acknowledge(void);

/* Signal end-of-interrupt for the given IRQ. */
void gic_eoi(uint32_t irq);

#endif
