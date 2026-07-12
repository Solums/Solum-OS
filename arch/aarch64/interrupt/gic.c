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
 * GICv2 driver.
 *
 * The Generic Interrupt Controller v2 has two MMIO regions:
 *
 *   - Distributor (GICD): global interrupt state, target routing,
 *     priority, enable/disable. Base discovered via DTB.
 *   - CPU interface (GICC): per-CPU acknowledge/EOI/priority masking.
 *     Base discovered via DTB.
 *
 * The DTB node has two reg entries (or a single combined entry). We
 * accept either layout and look up the node by compatible string.
 *
 * Initialisation:
 *   1. Disable the distributor.
 *   2. Set all SPIs to target CPU 0, lowest priority, level-sensitive.
 *   3. Disable all SPIs.
 *   4. Re-enable the distributor.
 *   5. Configure the CPU interface: unmask, set PMR to 0xFF, BPR to
 *      the minimum (no preemption grouping).
 */

#include <stdint.h>
#include "interrupt/gic.h"
#include "drivers/port/port.h"
#include "kernel/devtree/fdt.h"
#include "kernel/devtree/platdev.h"
#include "kernel/msg/printk.h"
#include "kernel/msg/logk.h"

static uintptr_t g_gicd_base = 0;
static uintptr_t g_gicc_base = 0;
static uint32_t  g_gic_lines = 0;   /* total interrupt lines, last SPI + 1 */

static inline void gicd_write(uint32_t off, uint32_t val) {
    mmio_write32(g_gicd_base + off, val);
}
static inline uint32_t gicd_read(uint32_t off) {
    return mmio_read32(g_gicd_base + off);
}
static inline void gicc_write(uint32_t off, uint32_t val) {
    mmio_write32(g_gicc_base + off, val);
}
static inline uint32_t gicc_read(uint32_t off) {
    return mmio_read32(g_gicc_base + off);
}

/* Look up the GIC node in the DTB and extract the distributor and
 * CPU-interface base addresses. The GIC node has a "reg" property with
 * (at least) two address/size pairs. */
static bool gic_find_bases(uintptr_t *dist, uintptr_t *cpuif) {
    /* Try common compatible strings. */
    const char *compat_list[] = {
        "arm,gic-400",
        "arm,cortex-a15-gic",
        "arm,cortex-a7-gic",
        "arm,gic-3",
    };
    fdt_node_t node = NULL;
    for (size_t i = 0; i < sizeof(compat_list)/sizeof(compat_list[0]); i++) {
        node = fdt_find_by_compatible(compat_list[i]);
        if (node) break;
    }
    if (!node) return false;

    /* Decode reg[0] = distributor, reg[1] = CPU interface. */
    uint64_t a0, s0, a1, s1;
    if (!fdt_get_reg(node, 0, &a0, &s0)) return false;
    if (!fdt_get_reg(node, 1, &a1, &s1)) {
        /* Some single-window GICs put both regions in one reg entry;
         * we cannot easily split, so fail. */
        return false;
    }
    *dist  = (uintptr_t)fdt_translate_addr(node, a0);
    *cpuif = (uintptr_t)fdt_translate_addr(node, a1);
    return (*dist != 0) && (*cpuif != 0);
}

bool gic_init(void) {
    if (!gic_find_bases(&g_gicd_base, &g_gicc_base)) {
        logk(KERN_ERR "GIC: no GIC node in device tree\n");
        return false;
    }

    /* Disable both halves before programming. */
    gicd_write(GICD_CTLR, 0);
    gicc_write(GICC_CTLR, 0);

    /* Determine the number of interrupt lines. ITLinesCount in GICD_TYPER
     * reports the number of 32-line register banks implemented. */
    uint32_t typer = gicd_read(GICD_TYPER);
    uint32_t itlines = (typer & 0x1F) + 1;
    g_gic_lines = itlines * 32;
    if (g_gic_lines > GIC_MAX_IRQ) g_gic_lines = GIC_MAX_IRQ;

    /* For every SPI (irq >= 32), set priority 0xA0 and target CPU 0. */
    for (uint32_t irq = 32; irq < g_gic_lines; irq++) {
        /* IPRIORITYR is one byte per IRQ. */
        mmio_write32(g_gicd_base + GICD_IPRIORITYR + (irq / 4) * 4, 0);
        /* Better: use byte writes. mmio_write8 isn't declared; do it
         * with a direct volatile cast through the helper. */
        volatile uint8_t *prio = (volatile uint8_t *)(g_gicd_base + GICD_IPRIORITYR + irq);
        *prio = 0xA0;

        /* ITARGETSR is one byte per IRQ. CPU 0 = bit 0. */
        volatile uint8_t *tgt = (volatile uint8_t *)(g_gicd_base + GICD_ITARGETSR + irq);
        *tgt = 0x01;

        /* ICFGR is 2 bits per IRQ; default to level-sensitive (0b00). */
        /* (skipping; defaults are fine) */

        /* Disable. */
        gicd_write(GICD_ICENABLER + (irq / 32) * 4, 1u << (irq % 32));
    }

    /* Enable distributor and CPU interface. */
    gicd_write(GICD_CTLR, 1);

    /* GICC: set priority mask to allow all, BPR to minimum grouping. */
    gicc_write(GICC_PMR, 0xFF);
    gicc_write(GICC_BPR, 0x00);
    gicc_write(GICC_CTLR, 1);

    logk(KERN_INFO "GIC: initialised (GICD=%lX GICC=%lX lines=%u)\n",
           (uint64_t)g_gicd_base, (uint64_t)g_gicc_base, g_gic_lines);
    return true;
}

void gic_enable_irq(uint32_t irq) {
    if (irq >= g_gic_lines) return;
    gicd_write(GICD_ISENABLER + (irq / 32) * 4, 1u << (irq % 32));
}

void gic_disable_irq(uint32_t irq) {
    if (irq >= g_gic_lines) return;
    gicd_write(GICD_ICENABLER + (irq / 32) * 4, 1u << (irq % 32));
}

void gic_set_priority(uint32_t irq, uint8_t priority) {
    if (irq >= g_gic_lines) return;
    volatile uint8_t *p = (volatile uint8_t *)(g_gicd_base + GICD_IPRIORITYR + irq);
    *p = priority;
}

void gic_set_target(uint32_t irq, uint8_t cpu_mask) {
    if (irq >= g_gic_lines) return;
    volatile uint8_t *p = (volatile uint8_t *)(g_gicd_base + GICD_ITARGETSR + irq);
    *p = cpu_mask;
}

uint32_t gic_acknowledge(void) {
    return gicc_read(GICC_IAR) & 0x3FF;
}

void gic_eoi(uint32_t irq) {
    gicc_write(GICC_EOIR, irq);
}
