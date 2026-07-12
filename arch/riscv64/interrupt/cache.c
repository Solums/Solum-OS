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
#include <stddef.h>
#include "interrupt/cache.h"
#include "kernel/devtree/fdt.h"
#include "libc/string.h"
#include "kernel/msg/printk.h"
#include "kernel/msg/logk.h"

bool riscv_has_zicbom = false;
uint32_t riscv_cbo_size = 64;   /* default until probed */

/* CBO instruction encodings. The instruction format is:
 *
 *   0000000 00001  rs1  000  00000  0001011    CBO.CLEAN
 *   0000000 00010  rs1  000  00000  0001011    CBO.INVAL
 *   0000000 00011  rs1  000  00000  0001011    CBO.FLUSH
 *
 * We use rs1 = a0 (x10) for the address, encoding the funct field in
 * the low 12 bits of the instruction word.
 *
 * The address in a0 must be aligned to the CBO block size; we mask
 * the low bits in the loop below.
 */
#define CBO_CLEAN  0x0010200B
#define CBO_INVAL  0x0020200B
#define CBO_FLUSH  0x0030200B

static inline void cbo_op(uintptr_t addr, uint32_t op) {
    register uintptr_t a0 asm("a0") = addr;
    asm volatile(
        ".word %1\n"
        : : "r"(a0), "i"(op) : "memory"
    );
}

static void cbo_range(const void *addr, size_t len, uint32_t op) {
    if (!addr || len == 0) return;
    uintptr_t start = (uintptr_t)addr & ~((uintptr_t)riscv_cbo_size - 1);
    uintptr_t end   = (uintptr_t)addr + len;
    for (uintptr_t p = start; p < end; p += riscv_cbo_size) {
        cbo_op(p, op);
    }
    asm volatile("fence rw, rw" ::: "memory");
}

void cache_flush_range(const void *addr, size_t len) {
    if (!riscv_has_zicbom) return;
    cbo_range(addr, len, CBO_CLEAN);
}

void cache_inval_range(const void *addr, size_t len) {
    if (!riscv_has_zicbom) return;
    cbo_range(addr, len, CBO_INVAL);
}

void cache_cleaninval_range(const void *addr, size_t len) {
    if (!riscv_has_zicbom) return;
    cbo_range(addr, len, CBO_FLUSH);
}

/* Parse the DTB: look for any CPU node whose `riscv,isa` contains
 * "zicbom" and read its `d-cache-block-size`. */
void cache_init(void) {
    /* Walk all CPU nodes under /cpus. */
    fdt_node_t root = fdt_get_root();
    if (!root) return;

    fdt_node_t cpus = NULL;
    for (fdt_node_t c = fdt_first_child(root); c; c = fdt_next_sibling(c)) {
        char name[64];
        fdt_get_name(c, name, sizeof(name));
        if (strcmp(name, "cpus") == 0) { cpus = c; break; }
    }
    if (!cpus) return;

    for (fdt_node_t cpu = fdt_first_child(cpus); cpu; cpu = fdt_next_sibling(cpu)) {
        const char *isa = fdt_get_prop_str(cpu, "riscv,isa", NULL);
        if (!isa) continue;
        /* isa is e.g. "rv64imafdch_zba_zbb_zicbom". Look for zicbom
         * as a NUL-or-underscore-separated token. */
        if (strstr(isa, "zicbom")) {
            riscv_has_zicbom = true;
        }
        /* d-cache-block-size is a u32 at the CPU node level. */
        uint32_t dsize = fdt_get_prop_u32(cpu, "d-cache-block-size", 0);
        if (dsize > 0) {
            riscv_cbo_size = dsize;
        }
    }

    if (riscv_has_zicbom) {
        logk(KERN_INFO "CACHE: Zicbom available, CBO block size = %u bytes\n",
               riscv_cbo_size);
    } else {
        logk(KERN_DEBUG "CACHE: Zicbom not detected; cache ops will be no-ops\n");
    }
}
