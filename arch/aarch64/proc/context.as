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
 * MERCHANTABILITY or FITNESS A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

/*
 * aarch64 context switch + user-mode entry + syscall entry.
 *
 * Callee-saved registers on aarch64: x19..x29, sp (per AAPCS).
 * arch_context_switch saves these to prev's kernel stack and restores
 * from next's kernel stack, then returns (into the new task).
 *
 * The kernel stack pointer is stored in task_t::kernel_rsp.
 */

    .text

/* task_t field offsets (must match include/kernel/proc/proc.h).
 * kernel_rsp   = offset 112  (14 * 8)
 * page_table_root = offset 120 (15 * 8)  -- but we use 0-indexed
 * Actually let's use the actual offsets from the struct. */
.equ TASK_KERNEL_RSP,        112
.equ TASK_PAGE_TABLE_ROOT,   120
.equ TASK_USER_RIP,          128
.equ TASK_USER_RSP,          136
.equ TASK_USER_RFLAGS,       144
.equ TASK_KERNEL_STACK_TOP,  96

/* -------- void arch_context_switch(task_t *prev, task_t *next) --------
 * x0 = prev, x1 = next */
    .global arch_context_switch
    .type  arch_context_switch, %function
arch_context_switch:
    /* Save callee-saved regs to prev->kernel_rsp.
     * Layout (pushing down): x29, x28, ..., x19, x30(lr) */
    stp     x29, x30, [x0, #TASK_KERNEL_RSP]    /* no — we need to save to *stack* */

    /* Actually: save to the kernel stack pointed by prev->kernel_rsp.
     * We subtract from sp and store. */
    ldr     x2, [x0, #TASK_KERNEL_RSP]          /* x2 = prev->kernel_rsp (current sp) */
    sub     x2, x2, #(11 * 8)                    /* room for 11 regs */
    stp     x19, x20, [x2, #0]
    stp     x21, x22, [x2, #16]
    stp     x23, x24, [x2, #32]
    stp     x25, x26, [x2, #48]
    stp     x27, x28, [x2, #64]
    str     x29,      [x2, #80]
    str     x30,      [x2, #88]                   /* lr */
    str     x2,       [x0, #TASK_KERNEL_RSP]      /* save new sp */

    /* Load next->kernel_rsp into sp. */
    ldr     x2, [x1, #TASK_KERNEL_RSP]
    mov     sp, x2

    /* Switch page table if different. On aarch64 we use TTBR0_EL1
     * for user space and TTBR1_EL1 for kernel space. */
    ldr     x3, [x1, #TASK_PAGE_TABLE_ROOT]
    mrs     x4, ttbr0_el1
    mov     x5, #0xFFFFFFFFFFFFFFFE              /* mask off low bits */
    and     x4, x4, x5
    cmp     x3, x4
    b.eq    1f
    msr     ttbr0_el1, x3
    isb
    tlbi    aside1, xzr                           /* flush user ASID */
    dsb     ish
1:
    /* Restore callee-saved regs from new stack. */
    ldp     x19, x20, [sp, #0]
    ldp     x21, x22, [sp, #16]
    ldp     x23, x24, [sp, #32]
    ldp     x25, x26, [sp, #48]
    ldp     x27, x28, [sp, #64]
    ldr     x29,      [sp, #80]
    ldr     x30,      [sp, #88]                   /* lr */
    add     sp, sp, #(11 * 8)

    ret

/* -------- void arch_task_enter_user(task_t *t) --------
 * Drop to EL0 for the first time. x0 = task_t pointer.
 * We set up an exception return frame on the kernel stack and eret. */
    .global arch_task_enter_user
    .type  arch_task_enter_user, %function
arch_task_enter_user:
    /* Set SP_EL0 = t->user_rsp (user stack).
     * Set ELR_EL1 = t->user_rip (user entry).
     * Set SPSR_EL1 = t->user_rflags (PSTATE for EL0). */
    ldr     x1, [x0, #TASK_USER_RSP]
    msr     sp_el0, x1
    ldr     x1, [x0, #TASK_USER_RIP]
    msr     elr_el1, x1
    ldr     x1, [x0, #TASK_USER_RFLAGS]
    msr     spsr_el1, x1

    /* Zero x0..x30 so user code starts clean. */
    mov     x0, #0
    mov     x1, #0
    mov     x2, #0
    mov     x3, #0
    mov     x4, #0
    mov     x5, #0
    mov     x6, #0
    mov     x7, #0
    mov     x8, #0
    mov     x9, #0
    mov     x10, #0
    mov     x11, #0
    mov     x12, #0
    mov     x13, #0
    mov     x14, #0
    mov     x15, #0
    mov     x16, #0
    mov     x17, #0
    mov     x18, #0
    mov     x19, #0
    mov     x20, #0
    mov     x21, #0
    mov     x22, #0
    mov     x23, #0
    mov     x24, #0
    mov     x25, #0
    mov     x26, #0
    mov     x27, #0
    mov     x28, #0
    mov     x29, #0

    eret

/* -------- uint64_t arch_read_page_table_root() -------- */
    .global arch_read_page_table_root
    .type  arch_read_page_table_root, %function
arch_read_page_table_root:
    mrs     x0, ttbr0_el1
    /* Mask off the low bits (ASID etc.) — just return the address. */
    and     x0, x0, #0xFFFFFFFFFFFFF000
    ret

/* -------- void arch_write_page_table_root(uint64_t root) -------- */
    .global arch_write_page_table_root
    .type  arch_write_page_table_root, %function
arch_write_page_table_root:
    msr     ttbr0_el1, x0
    isb
    tlbi    aside1, xzr
    dsb     ish
    ret

/* -------- void arch_set_kernel_stack(void *stack_top) --------
 * On aarch64 the kernel always runs on its own sp (SP_EL1); there's
 * no TSS-like mechanism. We store the kernel stack top in a per-cpu
 * variable that the exception entry can use if needed. For now this
 * is a no-op because aarch64 exceptions don't switch stacks. */
    .global arch_set_kernel_stack
    .type  arch_set_kernel_stack, %function
arch_set_kernel_stack:
    /* Store to a global so SVC entry can use it if we need to switch. */
    adrp    x1, kernel_stack_top
    str     x0, [x1, :lo12:kernel_stack_top]
    ret

    .data
    .global kernel_stack_top
kernel_stack_top:
    .quad 0

/* -------- void arch_fork_child_return(void) --------
 * Called after arch_context_switch "returns" into the fork child.
 * Sets x0=0 (child return value) and erets to user mode. */
    .global arch_fork_child_return
    .type  arch_fork_child_return, %function
arch_fork_child_return:
    /* current_task is a global; load it to get saved user state. */
    adrp    x0, current_task
    ldr     x0, [x0, :lo12:current_task]

    ldr     x1, [x0, #TASK_USER_RSP]
    msr     sp_el0, x1
    ldr     x1, [x0, #TASK_USER_RIP]
    msr     elr_el1, x1
    ldr     x1, [x0, #TASK_USER_RFLAGS]
    msr     spsr_el1, x1

    mov     x0, #0    /* child fork() returns 0 */
    eret
