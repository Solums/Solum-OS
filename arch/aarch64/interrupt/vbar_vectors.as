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
 * aarch64 exception vector table.
 *
 * The ARMv8 architecture requires a 2KB-aligned table of 16 vector
 * entries, each 128 bytes long, organised as:
 *
 *   [ 0] Current EL with SP0:  Sync / IRQ / FIQ / SError
 *   [ 4] Current EL with SPx:  Sync / IRQ / FIQ / SError
 *   [ 8] Lower EL using AArch64: Sync / IRQ / FIQ / SError
 *   [12] Lower EL using AArch32: Sync / IRQ / FIQ / SError
 *
 * We only use SPx (kernel runs on SP1). The other slots still need to
 * point somewhere safe in case of an unexpected exception. Each stub
 * pushes the vector-class index and jumps to the common trampoline.
 *
 * The vector table is built with macros so we get exactly 128 bytes
 * per slot.
 */

.text
.align  11

.global aarch64_vector_table
aarch64_vector_table:

/* Each slot is 128 bytes = 32 instructions. We use exactly:
 *   - 1 instruction: sub sp, sp, #(frame_size)   (or save-then-trampoline)
 *   - ... save registers ...
 *   - 1 instruction: b common_trampoline
 * The trampoline does the rest.
 *
 * For compactness we use a macro that emits a small "stub" per slot,
 * which just stores the vector class in x0 and branches to a per-class
 * save trampoline. This keeps each slot at <= 128 bytes.
 */

/* 16 entries: classes are
 *   0: Current-SP0 Sync    1: IRQ     2: FIQ     3: SError
 *   4: Current-SPx Sync    5: IRQ     6: FIQ     7: SError
 *   8: Lower-AArch64 Sync  9: IRQ    10: FIQ    11: SError
 *  12: Lower-AArch32 Sync 13: IRQ   14: FIQ    15: SError
 */

.macro VECTOR_ENTRY class
    .align 7
    /* Each entry must be <= 128 bytes. We branch to a per-class
     * handler that does the actual save/restore. */
    b   exc_class_\class
    .rept 31
        nop
    .endr
.endm

VECTOR_ENTRY 0
VECTOR_ENTRY 1
VECTOR_ENTRY 2
VECTOR_ENTRY 3
VECTOR_ENTRY 4
VECTOR_ENTRY 5
VECTOR_ENTRY 6
VECTOR_ENTRY 7
VECTOR_ENTRY 8
VECTOR_ENTRY 9
VECTOR_ENTRY 10
VECTOR_ENTRY 11
VECTOR_ENTRY 12
VECTOR_ENTRY 13
VECTOR_ENTRY 14
VECTOR_ENTRY 15

/* Common save trampoline. The frame layout matches
 * struct aarch64_exception_frame in vbar.h.
 *
 * On entry: x0 = vector class (0..15). The lower 2 bits tell us
 * Sync(0)/IRQ(1)/FIQ(2)/SError(3); bits[3:2] tell us the source.
 */
#define FRAME_SIZE (32 * 8 + 6 * 8)   /* x0..x30 (31 regs) + spsr + elr + esr + far + sp + class = 37 regs */
/* Actually: x0..x30 = 31 regs, plus spsr_el1, elr_el1, esr_el1,
 * far_el1, sp_el0, vector_class = 6 more. Total 37 entries. */
.set FRAME_SIZE, (37 * 8)

.macro SAVE_CTX
    sub sp, sp, #FRAME_SIZE

    /* Save x0..x29 */
    stp x0,  x1,  [sp, #0]
    stp x2,  x3,  [sp, #16]
    stp x4,  x5,  [sp, #32]
    stp x6,  x7,  [sp, #48]
    stp x8,  x9,  [sp, #64]
    stp x10, x11, [sp, #80]
    stp x12, x13, [sp, #96]
    stp x14, x15, [sp, #112]
    stp x16, x17, [sp, #128]
    stp x18, x19, [sp, #144]
    stp x20, x21, [sp, #160]
    stp x22, x23, [sp, #176]
    stp x24, x25, [sp, #192]
    stp x26, x27, [sp, #208]
    stp x28, x29, [sp, #224]

    /* Save x30, spsr_el1, elr_el1, esr_el1, far_el1, sp_el0, vector_class */
    str x30,      [sp, #240]
    mrs x1, spsr_el1
    str x1,       [sp, #248]
    mrs x1, elr_el1
    str x1,       [sp, #256]
    mrs x1, esr_el1
    str x1,       [sp, #264]
    mrs x1, far_el1
    str x1,       [sp, #272]
    mrs x1, sp_el0
    str x1,       [sp, #280]

    /* Stash vector class (was in x0; we just overwrote it). Re-read
     * from the saved x0 slot. */
    ldr x1, [sp, #0]
    str x1, [sp, #288]    /* vector_class */

    mov x0, sp
    bl  aarch64_exception_handler

    /* Restore x30 and exception regs. */
    ldr x30, [sp, #240]
    ldr x1,  [sp, #248]
    msr spsr_el1, x1
    ldr x1,  [sp, #256]
    msr elr_el1, x1
    /* esr/far/sp_el0 are read-only by us; restore not needed. */

    ldp x28, x29, [sp, #224]
    ldp x26, x27, [sp, #208]
    ldp x24, x25, [sp, #192]
    ldp x22, x23, [sp, #176]
    ldp x20, x21, [sp, #160]
    ldp x18, x19, [sp, #144]
    ldp x16, x17, [sp, #128]
    ldp x14, x15, [sp, #112]
    ldp x12, x13, [sp, #96]
    ldp x10, x11, [sp, #80]
    ldp x8,  x9,  [sp, #64]
    ldp x6,  x7,  [sp, #48]
    ldp x4,  x5,  [sp, #32]
    ldp x2,  x3,  [sp, #16]
    ldp x0,  x1,  [sp, #0]

    add sp, sp, #FRAME_SIZE
    eret
.endm

.align 4
exc_class_0:  /* SP0 Sync */   mov x0, #0 ; SAVE_CTX
exc_class_1:  /* SP0 IRQ */    mov x0, #1 ; SAVE_CTX
exc_class_2:  /* SP0 FIQ */    mov x0, #2 ; SAVE_CTX
exc_class_3:  /* SP0 SError */ mov x0, #3 ; SAVE_CTX
exc_class_4:  /* SPx Sync */   mov x0, #4 ; SAVE_CTX
exc_class_5:  /* SPx IRQ */    mov x0, #5 ; SAVE_CTX
exc_class_6:  /* SPx FIQ */    mov x0, #6 ; SAVE_CTX
exc_class_7:  /* SPx SError */ mov x0, #7 ; SAVE_CTX
exc_class_8:  mov x0, #8 ; SAVE_CTX
exc_class_9:  mov x0, #9 ; SAVE_CTX
exc_class_10: mov x0, #10 ; SAVE_CTX
exc_class_11: mov x0, #11 ; SAVE_CTX
exc_class_12: mov x0, #12 ; SAVE_CTX
exc_class_13: mov x0, #13 ; SAVE_CTX
exc_class_14: mov x0, #14 ; SAVE_CTX
exc_class_15: mov x0, #15 ; SAVE_CTX

/* Helper used by the C side to set VBAR_EL1. */
.type aarch64_get_vbar, %function
.global aarch64_get_vbar
aarch64_get_vbar:
    adr x0, aarch64_vector_table
    ret
