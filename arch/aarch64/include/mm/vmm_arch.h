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

#ifndef AARCH64_VMM_H
#define AARCH64_VMM_H

#include <stdint.h>

/* ARMv8-A EL1 stage-1 paging with 4 KiB granule and 48-bit VA.
 *
 *   VA [0:11]   page offset
 *   VA [12:20]  L3 index
 *   VA [21:29]  L2 index
 *   VA [30:38]  L1 index
 *   VA [39:47]  L0 index
 *
 * Descriptor bits (subset):
 *   bit 0  Valid
 *   bit 1  Table (0 = block, 1 = table for levels 0..2; for L3 it
 *            is always 1 and indicates a "page")
 *   bit 6  AP[1] = read-only (0) / read-write (1)
 *   bit 7  AP[2] = EL0 access (1) / EL1 only (0)
 *   bit 10 UXN
 *   bit 11 PXN
 *   AttrIdx (bits [2:4]) selects an MAIR_EL1 attribute.
 */

#define A64_DESC_VALID   (1u << 0)
#define A64_DESC_TABLE   (1u << 1)
#define A64_DESC_PAGE    (1u << 1)
#define A64_DESC_BLOCK   (0u << 1)

#define A64_PTE_AP_RW    (1u << 6)   /* AP[1] = 1 => writable */
#define A64_PTE_AP_USER  (1u << 7)   /* AP[2] = 1 => EL0 access */
#define A64_PTE_UXN      (1ull << 54)
#define A64_PTE_PXN      (1ull << 53)
#define A64_PTE_AF       (1u << 10)  /* Access Flag (must be set) */
#define A64_PTE_SH_IS    (3u << 8)   /* Inner Shareable */
#define A64_PTE_ADDR_MASK 0x0000FFFFFFFFF000ull

#define A64_L0_INDEX(va) (((va) >> 39) & 0x1FF)
#define A64_L1_INDEX(va) (((va) >> 30) & 0x1FF)
#define A64_L2_INDEX(va) (((va) >> 21) & 0x1FF)
#define A64_L3_INDEX(va) (((va) >> 12) & 0x1FF)

/* MAIR attribute indices we use. */
#define A64_ATTR_NORMAL   0   /* Normal, WB, inner+outer */
#define A64_ATTR_NORMAL_NC 1  /* Normal, Non-Cacheable */
#define A64_ATTR_DEVICE   2   /* Device-nGnRnE */

typedef uint64_t a64_pte_t;

#endif
