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

#ifndef AARCH64_CACHE_H
#define AARCH64_CACHE_H

#include <stdint.h>
#include <stddef.h>

/* Read CTR_EL0 and decode the D-min-line field. */
static inline uint32_t cache_dcache_line_size(void) {
    uint64_t ctr;
    asm volatile("mrs %0, ctr_el0" : "=r"(ctr));
    uint32_t dmin = (uint32_t)((ctr >> 16) & 0xF);
    return 4u << dmin;
}

/* Read CTR_EL0 and decode the I-min-line field. */
static inline uint32_t cache_icache_line_size(void) {
    uint64_t ctr;
    asm volatile("mrs %0, ctr_el0" : "=r"(ctr));
    uint32_t imin = (uint32_t)(ctr & 0xF);
    return 4u << imin;
}

/* Clean data cache to point of coherency. `addr` is virtual. */
void cache_flush_dcache_poc(const void *addr, size_t len);

/* Clean and invalidate data cache to point of coherency. */
void cache_inval_dcache_poc(const void *addr, size_t len);

/* Invalidate instruction cache to point of unification, with a
 * matching DSB/ISB pair so the effect is visible to subsequent
 * instruction fetches. */
void cache_inval_icache_pou(const void *addr, size_t len);

/* Full-system barriers. Wrappers for the architecture's barrier
 * classes; using these instead of the raw mnemonics makes intent
 * clearer at call sites. */
static inline void barrier_dsb_ish(void)  { asm volatile("dsb ish"  ::: "memory"); }
static inline void barrier_dmb_ish(void)  { asm volatile("dmb ish"  ::: "memory"); }
static inline void barrier_isb(void)      { asm volatile("isb"      ::: "memory"); }

#endif
