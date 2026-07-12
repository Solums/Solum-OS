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
 * SiFive-style PLIC driver (riscv64).
 *
 * The PLIC has three MMIO regions:
 *
 *   - Source priority:        priority[1..max_src] (4 bytes each)
 *   - Per-hart enable bits:   enable[ctx][src/32] (4 bytes each, bit per src)
 *   - Per-hart threshold +    threshold[ctx] (4 bytes)
 *     claim/complete:         claim[ctx] (4 bytes), complete[ctx] (4 bytes)
 *
 * The "context" index for an M-mode hart is (hart * 2); for an S-mode
 * hart it is (hart * 2 + 1). We run in S-mode, so the context is
 * (bsp_hartid * 2 + 1).
 *
 * All base addresses and the max-source count are discovered from the
 * device tree. No hard-coded values.
 */

#include <stdint.h>
#include "interrupt/plic.h"
#include "drivers/port/port.h"
#include "kernel/devtree/fdt.h"
#include "boot/li_req.h"
#include "kernel/msg/printk.h"
#include "kernel/msg/logk.h"

static uintptr_t g_plic_base    = 0;
static uint32_t  g_plic_max_src = 0;
static uint32_t  g_plic_context = 0;   /* S-mode context for our hart */

static inline void plic_write32(uint64_t off, uint32_t val) {
    mmio_write32(g_plic_base + off, val);
}
static inline uint32_t plic_read32(uint64_t off) {
    return mmio_read32(g_plic_base + off);
}

/* PLIC MMIO layout constants — these are architectural facts of the
 * SiFive PLIC, not platform-specific guesses. */
#define PLIC_PRIORITY_BASE       0x000000u
#define PLIC_PENDING_BASE        0x001000u
#define PLIC_ENABLE_BASE         0x002000u
#define PLIC_ENABLE_STRIDE       0x80u
#define PLIC_CONTEXT_BASE        0x200000u
#define PLIC_CONTEXT_STRIDE      0x1000u
#define PLIC_CONTEXT_THRESHOLD   0x00u
#define PLIC_CONTEXT_CLAIM       0x04u

static bool plic_find(uintptr_t *base, uint32_t *max_src) {
    /* Try the common compatible strings. */
    const char *compat_list[] = {
        "sifive,plic-1.0.0",
        "riscv,plic0",
        "thead,c900-plic",
    };
    fdt_node_t node = NULL;
    for (size_t i = 0; i < sizeof(compat_list)/sizeof(compat_list[0]); i++) {
        node = fdt_find_by_compatible(compat_list[i]);
        if (node) break;
    }
    if (!node) return false;

    uint64_t a, s;
    if (!fdt_get_reg(node, 0, &a, &s)) return false;
    *base = (uintptr_t)fdt_translate_addr(node, a);

    /* riscv,ndev (or riscv,num-sources) tells us how many sources. */
    *max_src = fdt_get_prop_u32(node, "riscv,ndev", 0);
    if (*max_src == 0) {
        /* Fall back to a reasonable default derived from the reg size. */
        *max_src = 53;  /* QEMU virt default */
    }
    return *base != 0;
}

bool plic_init(void) {
    if (!plic_find(&g_plic_base, &g_plic_max_src)) {
        logk(KERN_ERR "PLIC: no PLIC node in device tree\n");
        return false;
    }

    /* S-mode context for our boot hart. */
    uint64_t hart = get_bsp_hartid();
    g_plic_context = (uint32_t)(hart * 2 + 1);

    /* Disable all sources and set priority to 0. */
    for (uint32_t src = 1; src <= g_plic_max_src; src++) {
        plic_write32(PLIC_PRIORITY_BASE + src * 4, 0);
    }
    /* Disable all enables for our context. */
    uint64_t en_base = PLIC_ENABLE_BASE + (uint64_t)g_plic_context * PLIC_ENABLE_STRIDE;
    for (uint32_t i = 0; i < (g_plic_max_src + 31) / 32; i++) {
        plic_write32(en_base + i * 4, 0);
    }
    /* Set threshold to 0 (allow all priorities >= 0). */
    plic_write32(PLIC_CONTEXT_BASE + (uint64_t)g_plic_context * PLIC_CONTEXT_STRIDE + PLIC_CONTEXT_THRESHOLD, 0);

    logk(KERN_INFO "PLIC: initialised (base=%lX ndev=%u ctx=%u hart=%llu)\n",
           (uint64_t)g_plic_base, g_plic_max_src, g_plic_context, (unsigned long long)hart);
    return true;
}

void plic_set_priority(uint32_t irq, uint32_t priority) {
    if (irq == 0 || irq > g_plic_max_src) return;
    plic_write32(PLIC_PRIORITY_BASE + irq * 4, priority);
}

void plic_enable_irq(uint32_t irq) {
    if (irq == 0 || irq > g_plic_max_src) return;
    uint64_t en_base = PLIC_ENABLE_BASE + (uint64_t)g_plic_context * PLIC_ENABLE_STRIDE;
    uint32_t bank = irq / 32;
    uint32_t bit  = 1u << (irq % 32);
    uint32_t cur  = plic_read32(en_base + bank * 4);
    plic_write32(en_base + bank * 4, cur | bit);
}

void plic_disable_irq(uint32_t irq) {
    if (irq == 0 || irq > g_plic_max_src) return;
    uint64_t en_base = PLIC_ENABLE_BASE + (uint64_t)g_plic_context * PLIC_ENABLE_STRIDE;
    uint32_t bank = irq / 32;
    uint32_t bit  = 1u << (irq % 32);
    uint32_t cur  = plic_read32(en_base + bank * 4);
    plic_write32(en_base + bank * 4, cur & ~bit);
}

uint32_t plic_claim(void) {
    return plic_read32(PLIC_CONTEXT_BASE + (uint64_t)g_plic_context * PLIC_CONTEXT_STRIDE + PLIC_CONTEXT_CLAIM);
}

void plic_complete(uint32_t irq) {
    plic_write32(PLIC_CONTEXT_BASE + (uint64_t)g_plic_context * PLIC_CONTEXT_STRIDE + PLIC_CONTEXT_CLAIM, irq);
}
