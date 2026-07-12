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
 * RISC-V cache-management helpers.
 *
 * On RISC-V the cache-management instructions (CBO.CLEAN / CBO.INVAL /
 * CBO.FLUSH) are part of the Zicbom extension. The instruction
 * encoding requires that the address be aligned to the CBO block size,
 * which is reported by CSR `menvcfg` (M-mode) or in the device tree
 * (icache/dcache-block-size of the CPU node). Since we run in S-mode,
 * we read it from the DTB on init.
 *
 * If the kernel was built without Zicbom (no `zicbom` in -march), the
 * inline-asm encodings below still assemble because we use the raw
 * `.word` form — but executing them on hardware that doesn't support
 * the extension would raise an illegal-instruction exception. We
 * therefore gate them behind `riscv_has_zicbom`, which is set during
 * boot by parsing CPU `riscv,isa` strings from the DTB.
 *
 * When Zicbom is not present, callers fall back to the older "flush
 * the whole cache by doing CMOs across the entire address range"
 * approach via the SBI runtime, which is left as a TODO.
 */

#ifndef RISCV64_CACHE_H
#define RISCV64_CACHE_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

/* Set to true by cache_init() if any CPU in the DTB advertises
 * "zicbom" in its riscv,isa string. */
extern bool riscv_has_zicbom;
extern uint32_t riscv_cbo_size;

/* Probe the DTB for Zicbom support and CBO block size. Called once
 * during early boot. */
void cache_init(void);

/* Flush/clean/invalidate a range. No-op if Zicbom is not supported. */
void cache_flush_range  (const void *addr, size_t len);  /* clean */
void cache_inval_range  (const void *addr, size_t len);  /* invalidate */
void cache_cleaninval_range(const void *addr, size_t len); /* clean + invalidate */

#endif
