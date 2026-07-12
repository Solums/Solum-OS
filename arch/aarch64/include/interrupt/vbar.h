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

#ifndef AARCH64_VBAR_H
#define AARCH64_VBAR_H

#include <stdint.h>

/* On aarch64 the vector table has 16 entries of 128 bytes each, grouped
 * into four classes (SP0, SPx, AArch64) × four types (Sync, IRQ, FIQ,
 * SError). We use a single alignment trick: every entry is a 128-byte
 * aligned block of instructions. */

#define VBAR_VECTOR_SIZE  128
#define VBAR_ENTRIES      16
#define VBAR_TABLE_SIZE   (VBAR_VECTOR_SIZE * VBAR_ENTRIES)

/* The exception frame pushed by the trampoline. Matches the save order
 * in vbar_vectors.as. */
struct aarch64_exception_frame {
    uint64_t x0, x1, x2, x3, x4, x5, x6, x7;
    uint64_t x8, x9, x10, x11, x12, x13, x14, x15;
    uint64_t x16, x17, x18, x19, x20, x21, x22, x23;
    uint64_t x24, x25, x26, x27, x28, x29, x30;
    uint64_t spsr_el1;
    uint64_t elr_el1;
    uint64_t esr_el1;
    uint64_t far_el1;
    uint64_t sp_el0;
    uint64_t vector_class;  /* 0=Sync, 1=IRQ, 2=FIQ, 3=SError */
};

/* Asm trampoline calls this. */
void aarch64_exception_handler(struct aarch64_exception_frame *frame);

/* Returns the address of the vector table. */
void *aarch64_get_vbar(void);

#endif
