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
 * riscv64 trap entry.
 *
 * The trap vector (stvec) is set to direct mode pointing at
 * riscv64_trap_entry. On any trap (interrupt or exception), the CPU
 * jumps here with all GP registers unchanged. We save every register
 * to a frame on the kernel stack and call riscv64_trap_handler().
 *
 * Frame layout matches `struct riscv64_trap_frame` in trap.h:
 *   31 GP registers (ra, sp, gp, tp, t0..t2, s0..s1, a0..a7,
 *                   s2..s11, t3..t6) + 4 CSRs (sepc, scause, stval,
 *                   sstatus) = 35 entries.
 *
 * We reserve t0 as a scratch register for computing the original sp.
 * It must be saved first.
 */

.text
.align 2

.set FRAME_SIZE, (35 * 8)

.global riscv64_trap_entry
riscv64_trap_entry:
    addi sp, sp, -FRAME_SIZE

    /* Save t0 first so we can use it as scratch. */
    sd   t0,   32(sp)

    /* Compute original sp and store it to its slot. */
    addi t0, sp, FRAME_SIZE
    sd   t0,   8(sp)

    /* Now save the rest of the GP registers in struct order. */
    sd   ra,   0(sp)
    sd   gp,   16(sp)
    sd   tp,   24(sp)
    /* t0 already saved to 32(sp) */
    sd   t1,   40(sp)
    sd   t2,   48(sp)
    sd   s0,   56(sp)
    sd   s1,   64(sp)
    sd   a0,   72(sp)
    sd   a1,   80(sp)
    sd   a2,   88(sp)
    sd   a3,   96(sp)
    sd   a4,   104(sp)
    sd   a5,   112(sp)
    sd   a6,   120(sp)
    sd   a7,   128(sp)
    sd   s2,   136(sp)
    sd   s3,   144(sp)
    sd   s4,   152(sp)
    sd   s5,   160(sp)
    sd   s6,   168(sp)
    sd   s7,   176(sp)
    sd   s8,   184(sp)
    sd   s9,   192(sp)
    sd   s10,  200(sp)
    sd   s11,  208(sp)
    sd   t3,   216(sp)
    sd   t4,   224(sp)
    sd   t5,   232(sp)
    sd   t6,   240(sp)

    /* Save CSRs. */
    csrr t0, sepc
    sd   t0, 248(sp)
    csrr t0, scause
    sd   t0, 256(sp)
    csrr t0, stval
    sd   t0, 264(sp)
    csrr t0, sstatus
    sd   t0, 272(sp)

    /* Pass frame pointer to C handler. */
    mv   a0, sp
    call riscv64_trap_handler

    /* Restore CSRs that may have changed (sepc, sstatus). The handler
     * is not supposed to modify scause/stval, but we restore them too
     * for symmetry — they're read-only by us. */
    ld   t0, 248(sp)
    csrw sepc, t0
    ld   t0, 272(sp)
    csrw sstatus, t0

    /* Restore GP registers. We restore t0 last because we use it as
     * scratch for the CSR restores above. */
    ld   ra,   0(sp)
    ld   gp,   16(sp)
    ld   tp,   24(sp)
    ld   t1,   40(sp)
    ld   t2,   48(sp)
    ld   s0,   56(sp)
    ld   s1,   64(sp)
    ld   a0,   72(sp)
    ld   a1,   80(sp)
    ld   a2,   88(sp)
    ld   a3,   96(sp)
    ld   a4,   104(sp)
    ld   a5,   112(sp)
    ld   a6,   120(sp)
    ld   a7,   128(sp)
    ld   s2,   136(sp)
    ld   s3,   144(sp)
    ld   s4,   152(sp)
    ld   s5,   160(sp)
    ld   s6,   168(sp)
    ld   s7,   176(sp)
    ld   s8,   184(sp)
    ld   s9,   192(sp)
    ld   s10,  200(sp)
    ld   s11,  208(sp)
    ld   t3,   216(sp)
    ld   t4,   224(sp)
    ld   t5,   232(sp)
    ld   t6,   240(sp)
    ld   t0,   32(sp)

    addi sp, sp, FRAME_SIZE
    sret
