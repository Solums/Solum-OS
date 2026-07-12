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

#ifndef RISCV64_VMM_H
#define RISCV64_VMM_H

#include <stdint.h>

/* RISC-V Sv39 paging.
 *
 *   VA [0:11]   page offset
 *   VA [12:20]  L3 / level-0 index
 *   VA [21:29]  L2 / level-1 index
 *   VA [30:38]  L1 / level-2 index
 *
 * PTE bits:
 *   bit 0   V (valid)
 *   bit 1   R (readable)
 *   bit 2   W (writable)
 *   bit 3   X (executable)
 *   bit 4   U (user)
 *   bit 5   G (global)
 *   bit 6   A (accessed)
 *   bit 7   D (dirty)
 *
 * PBMT bits [61:62] (Sv39 extension): 0=NA, 1=NC, 2=IO.
 */

#define RV_PTE_V  (1u << 0)
#define RV_PTE_R  (1u << 1)
#define RV_PTE_W  (1u << 2)
#define RV_PTE_X  (1u << 3)
#define RV_PTE_U  (1u << 4)
#define RV_PTE_G  (1u << 5)
#define RV_PTE_A  (1u << 6)
#define RV_PTE_D  (1u << 7)

#define RV_PTE_PBMT_NC (1ull << 61)
#define RV_PTE_PBMT_IO (2ull << 61)

#define RV_PTE_ADDR_MASK 0x003FFFFFFFFFFC00ull

/* For intermediate (non-leaf) PTEs: V=1, R=W=X=0 means "pointer to next
 * level". The shift-by-10 stores the physical address of the next table. */
#define RV_PTE_TABLE (RV_PTE_V)

#define RV_L1_INDEX(va) (((va) >> 30) & 0x1FF)
#define RV_L2_INDEX(va) (((va) >> 21) & 0x1FF)
#define RV_L3_INDEX(va) (((va) >> 12) & 0x1FF)

typedef uint64_t rv_pte_t;

#endif
