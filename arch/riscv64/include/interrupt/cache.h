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
