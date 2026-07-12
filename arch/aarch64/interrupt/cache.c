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

void cache_flush_dcache_poc(const void *addr, size_t len) {
    if (!addr || len == 0) return;
    uint32_t line = cache_dcache_line_size();
    uintptr_t start = (uintptr_t)addr & ~((uintptr_t)line - 1);
    uintptr_t end   = (uintptr_t)addr + len;
    for (uintptr_t p = start; p < end; p += line) {
        asm volatile("dc cvac, %0" : : "r"(p) : "memory");
    }
    asm volatile("dsb ish" ::: "memory");
}

void cache_inval_dcache_poc(const void *addr, size_t len) {
    if (!addr || len == 0) return;
    uint32_t line = cache_dcache_line_size();
    uintptr_t start = (uintptr_t)addr & ~((uintptr_t)line - 1);
    uintptr_t end   = (uintptr_t)addr + len;
    for (uintptr_t p = start; p < end; p += line) {
        asm volatile("dc civac, %0" : : "r"(p) : "memory");
    }
    asm volatile("dsb ish" ::: "memory");
}

void cache_inval_icache_pou(const void *addr, size_t len) {
    if (!addr || len == 0) return;
    uint32_t line = cache_icache_line_size();
    uintptr_t start = (uintptr_t)addr & ~((uintptr_t)line - 1);
    uintptr_t end   = (uintptr_t)addr + len;
    for (uintptr_t p = start; p < end; p += line) {
        asm volatile("ic ivau, %0" : : "r"(p) : "memory");
    }
    asm volatile("dsb ish" ::: "memory");
    asm volatile("isb" ::: "memory");
}
