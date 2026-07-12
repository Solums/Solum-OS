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
 * aarch64 cache and barrier helpers.
 *
 * CTR_EL0 reports the architecture's minimum cache-line size, in two
 * fields: DminLine (bits[19:16]) for D-cache and IminLine (bits[3:0])
 * for I-cache. The line size is encoded as log2(words_per_line) - 2,
 * so the actual size in bytes is 4 << DminLine (or IminLine).
 *
 * We expose this as `cache_line_size()` so drivers can issue the
 * correct DC CVAC / DC CIVAC / IC IVAU maintenance by line. We also
 * provide convenience helpers for the most common operations:
 *
 *   cache_flush_dcache_poc(addr, len)  — clean to point of coherency
 *   cache_inval_dcache_poc(addr, len)  — clean+invalidate to PoC
 *   cache_inval_icache_pou(addr, len)  — invalidate to point of unification
 *
 * These are needed by:
 *   - The framebuffer driver when flushing scan-out buffers on non-coherent
 *     display controllers.
 *   - Self-modifying code (trampoline patching, JIT).
 *   - DMA descriptors when handing buffers to a bus master that does
 *     not snoop the CPU cache.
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
