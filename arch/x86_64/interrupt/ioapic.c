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
#include "interrupt/apic.h"
#include "drivers/port/port.h"
#include "boot/li_req.h"
#include "kernel/msg/logk.h"

/* I/O APIC registers are accessed via two MMIO ports:
 *   IOREGSEL (offset 0x00) — select the register
 *   IOREGWIN (offset 0x10) — read/write the selected register */
#define IOAPIC_REGSEL  0x00
#define IOAPIC_REGWIN  0x10

/* I/O APIC register IDs. */
#define IOAPIC_ID       0x00
#define IOAPIC_VER      0x01
#define IOAPIC_ARB      0x02
#define IOAPIC_REDTBL   0x10  /* base; entries are 2 regs apart */

/* Default I/O APIC base (QEMU virt). */
#define IOAPIC_DEFAULT_BASE  0xFEC00000u

/* ISA IRQ -> vector mapping. We use the same layout as the legacy
 * 8259 PIC remap: IRQ0-15 -> vectors 32-47. */
#define IOAPIC_IRQ0_VECTOR  32

static volatile uint8_t *ioapic_base = NULL;

static inline void ioapic_write(uint32_t reg, uint32_t val) {
    if (!ioapic_base) return;
    *(volatile uint32_t *)(ioapic_base + IOAPIC_REGSEL) = reg;
    *(volatile uint32_t *)(ioapic_base + IOAPIC_REGWIN) = val;
}

static inline uint32_t ioapic_read(uint32_t reg) {
    if (!ioapic_base) return 0;
    *(volatile uint32_t *)(ioapic_base + IOAPIC_REGSEL) = reg;
    return *(volatile uint32_t *)(ioapic_base + IOAPIC_REGWIN);
}

/* Each redirection table entry is 64 bits, spread across two 32-bit
 * registers at indices (IOAPIC_REDTBL + 2*n) and (+1). */
struct ioapic_redir {
    uint32_t lo;
    uint32_t hi;
};

static void ioapic_set_redir(uint32_t irq, uint64_t val) {
    ioapic_write(IOAPIC_REDTBL + irq * 2,     (uint32_t)(val & 0xFFFFFFFF));
    ioapic_write(IOAPIC_REDTBL + irq * 2 + 1, (uint32_t)(val >> 32));
}

static uint64_t ioapic_get_redir(uint32_t irq) {
    uint32_t lo = ioapic_read(IOAPIC_REDTBL + irq * 2);
    uint32_t hi = ioapic_read(IOAPIC_REDTBL + irq * 2 + 1);
    return ((uint64_t)hi << 32) | lo;
}

/* Build a redirection entry for a given IRQ -> vector mapping.
 * Delivery mode = fixed (0), destination mode = physical (0),
 * delivery status = idle, polarity = active-high, trigger = edge,
 * mask = 0 (unmasked). Destination = LAPIC ID of BSP. */
static uint64_t make_redir(uint32_t vector, bool masked) {
    uint64_t val = vector;          /* bits [7:0] = vector */
    /* bit 8 = delivery status (0=idle) */
    /* bit 11 = destination mode (0=physical) */
    /* bit 13 = polarity (0=active high) */
    /* bit 15 = trigger mode (0=edge) */
    if (masked) val |= (1u << 16);  /* bit 16 = mask */
    /* bits [63:56] = destination APIC ID. Set to BSP's LAPIC ID so
     * the interrupt is delivered to the correct CPU. */
    val |= ((uint64_t)lapic_get_id() << 56);
    return val;
}

void ioapic_init(void) {
    /* Access IOAPIC MMIO through the HHDM, same as LAPIC. */
    ioapic_base = (volatile uint8_t *)phys_to_virt(IOAPIC_DEFAULT_BASE);

    /* Read the version register to get the max redirection entries. */
    uint32_t ver = ioapic_read(IOAPIC_VER);
    uint32_t max_entries = (ver >> 16) & 0xFF;
    if (max_entries == 0) max_entries = 24;  /* fallback */

    /* Mask all redirection entries initially. */
    for (uint32_t i = 0; i < max_entries; i++) {
        ioapic_set_redir(i, make_redir(IOAPIC_IRQ0_VECTOR + i, true));
    }

    logk(KERN_INFO "IOAPIC: initialized at %p, %u entries\n",
         (void *)ioapic_base, max_entries);
}

void ioapic_mask(uint32_t irq) {
    uint64_t entry = ioapic_get_redir(irq);
    entry |= (1u << 16);  /* set mask bit */
    ioapic_set_redir(irq, entry);
}

void ioapic_unmask(uint32_t irq) {
    uint64_t entry = ioapic_get_redir(irq);
    entry &= ~(1u << 16);  /* clear mask bit */
    ioapic_set_redir(irq, entry);
}
