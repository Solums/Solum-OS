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

#ifndef X86_64_VMM_H
#define X86_64_VMM_H

#include <stdint.h>

/* x86_64 long-mode 4-level paging.
 *
 *   VA [0:11]   page offset
 *   VA [12:20]  PT index      (PTE)
 *   VA [21:29]  PD index      (PDE)
 *   VA [30:38]  PDP index     (PDPE)
 *   VA [39:47]  PML4 index    (PML4E)
 *
 * PTE bits (subset):
 *   bit 0  Present
 *   bit 1  Writable
 *   bit 2  User
 *   bit 5  Accessed
 *   bit 6  Dirty
 *   bit 7  Page Size (PS=1 in PDE => 2 MiB page)
 *   bit 8  Global
 *   bit 63 NX (must be set in IA32_EFER.NXE for it to take effect)
 */

#define X86_PTE_PRESENT  (1u << 0)
#define X86_PTE_WRITE    (1u << 1)
#define X86_PTE_USER     (1u << 2)
#define X86_PTE_PS       (1u << 7)
#define X86_PTE_GLOBAL   (1u << 8)
#define X86_PTE_NX       (1ull << 63)
#define X86_PTE_ADDR_MASK 0x000FFFFFFFFFF000ull

#define X86_PML4_INDEX(va) (((va) >> 39) & 0x1FF)
#define X86_PDPT_INDEX(va) (((va) >> 30) & 0x1FF)
#define X86_PD_INDEX(va)   (((va) >> 21) & 0x1FF)
#define X86_PT_INDEX(va)   (((va) >> 12) & 0x1FF)

/* Page-table type. */
typedef uint64_t x86_pte_t;

#endif
