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

#ifndef RISCV64_TRAP_H
#define RISCV64_TRAP_H

#include <stdint.h>

/* Saved register frame for riscv64 traps. Matches the asm trampoline
 * save order in trap_entry.as. */
struct riscv64_trap_frame {
    uint64_t ra,  sp,  gp,  tp;
    uint64_t t0,  t1,  t2;
    uint64_t s0,  s1;
    uint64_t a0,  a1,  a2,  a3,  a4,  a5,  a6,  a7;
    uint64_t s2,  s3,  s4,  s5,  s6,  s7,  s8,  s9,  s10, s11;
    uint64_t t3,  t4,  t5,  t6;
    uint64_t sepc;
    uint64_t scause;
    uint64_t stval;
    uint64_t sstatus;
};

/* CSR definitions (subset). */
#define RISCV_SSTATUS_SIE   (1u << 1)
#define RISCV_SSTATUS_SPIE  (1u << 5)
#define RISCV_SSTATUS_SPP   (1u << 8)

#define RISCV_SCAUSE_IRQ          0x8000000000000000ULL
#define RISCV_SCAUSE_CODE_MASK    0x7FFFFFFFFFFFFFFFULL

/* Interrupt cause codes (scause with high bit set). */
#define RISCV_INT_S_SOFTWARE    1
#define RISCV_INT_S_TIMER       5
#define RISCV_INT_S_EXTERNAL    9

/* Exception cause codes (scause with high bit clear). */
#define RISCV_EXC_INST_ADDR_MISALIGNED  0
#define RISCV_EXC_INST_ACCESS_FAULT     1
#define RISCV_EXC_ILLEGAL_INSTRUCTION   2
#define RISCV_EXC_BREAKPOINT            3
#define RISCV_EXC_LOAD_ADDR_MISALIGNED  4
#define RISCV_EXC_LOAD_ACCESS_FAULT     5
#define RISCV_EXC_STORE_ADDR_MISALIGNED 6
#define RISCV_EXC_STORE_ACCESS_FAULT    7
#define RISCV_EXC_ECALL_UMODE           8
#define RISCV_EXC_ECALL_SMODE           9
#define RISCV_EXC_INST_PAGE_FAULT       12
#define RISCV_EXC_LOAD_PAGE_FAULT       13
#define RISCV_EXC_STORE_PAGE_FAULT      15

/* Asm trampoline calls this. */
void riscv64_trap_handler(struct riscv64_trap_frame *frame);

#endif
