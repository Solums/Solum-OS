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
 * x86_64 context switch + user-mode entry + syscall entry.
 *
 * CRITICAL: syscall_entry must NOT use R12-R15 as scratch — they are
 * callee-saved and user code depends on them being preserved across
 * syscalls. We save user RSP and syscall number directly to the stack
 * frame instead.
 */

.intel_syntax noprefix
.text

/* task_t field offsets. */
.equ TASK_PID,               0
.equ TASK_KERNEL_RSP,       48
.equ TASK_KERNEL_STACK_TOP, 64
.equ TASK_PAGE_TABLE_ROOT,  72
.equ TASK_USER_RIP,         80
.equ TASK_USER_RSP,         88
.equ TASK_USER_RFLAGS,      96

/* Segment selectors. */
.equ KERNEL_CS,  0x08
.equ KERNEL_DS,  0x10
.equ USER_CS,    0x1B
.equ USER_DS,    0x23

/* -------- void arch_context_switch(task_t *prev, task_t *next) -------- */
.global arch_context_switch
arch_context_switch:
    push rbp
    push rbx
    push r12
    push r13
    push r14
    push r15

    mov [rdi + TASK_KERNEL_RSP], rsp
    mov rsp, [rsi + TASK_KERNEL_RSP]

    mov rax, [rsi + TASK_PAGE_TABLE_ROOT]
    mov rdx, cr3
    and rdx, ~0xFFFull
    cmp rax, rdx
    je .Lno_cr3_switch
    mov cr3, rax
.Lno_cr3_switch:

    push rdi
    push rsi
    mov rdi, [rsi + TASK_KERNEL_STACK_TOP]
    call arch_set_kernel_stack
    pop rsi
    pop rdi

    pop r15
    pop r14
    pop r13
    pop r12
    pop rbx
    pop rbp
    ret

/* -------- void arch_task_enter_user(task_t *t) -------- */
.global arch_task_enter_user
arch_task_enter_user:
    mov rdi, [rip + current_task]

    push rdi
    mov rdi, [rdi + TASK_KERNEL_STACK_TOP]
    call arch_set_kernel_stack
    pop rdi

    mov ax, USER_DS
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax

    mov rax, [rdi + TASK_USER_RIP]
    mov rcx, [rdi + TASK_USER_RSP]
    mov r11, [rdi + TASK_USER_RFLAGS]

    /* Zero all GPRs so user code starts clean. */
    xor rbx, rbx
    xor rdx, rdx
    xor rbp, rbp
    xor rsi, rsi
    xor r8, r8
    xor r9, r9
    xor r10, r10
    xor r12, r12
    xor r13, r13
    xor r14, r14
    xor r15, r15
    /* rdi = 0 too (we're done with it). */
    xor rdi, rdi

    push USER_DS
    push rcx
    push r11
    push USER_CS
    push rax
    iretq

/* -------- syscall entry point -------- */
/* On SYSCALL: rax=nr, rdi/rsi/rdx/r10/r8/r9=args, rcx=user RIP,
 *             r11=user RFLAGS, rsp=user RSP.
 *
 * We must save ALL user GPRs and restore them on return. We must
 * NOT clobber any register that user code expects to be preserved
 * (all GPRs except RAX which holds the return value, and RCX/R11
 * which SYSCALL itself clobbers).
 *
 * Strategy: switch to kernel stack, save all GPRs, build syscall_frame
 * and IRET frame, call dispatcher, restore all GPRs, IRET.
 *
 * We don't use R12-R15 as scratch. Instead, we save user RSP and
 * syscall number into the stack frame directly.
 *
 * Stack layout (256 bytes, 16-byte aligned):
 *   rsp+0   .. rsp+63:  syscall_frame {args[6], nr, arch_frame}
 *   rsp+64  .. rsp+199: saved GPRs (17 slots: rax..r15 + user_rsp)
 *   rsp+200 .. rsp+239: IRET frame {RIP, CS, RFLAGS, RSP, SS}
 *   rsp+240 .. rsp+255: padding for alignment
 */
.equ FRAME_SIZE, 256
.equ SF_ARGS0,   0     /* args[0] = rdi */
.equ SF_ARGS1,   8     /* args[1] = rsi */
.equ SF_ARGS2,   16    /* args[2] = rdx */
.equ SF_ARGS3,   24    /* args[3] = r10 */
.equ SF_ARGS4,   32    /* args[4] = r8  */
.equ SF_ARGS5,   40    /* args[5] = r9  */
.equ SF_NR,      48    /* nr */
.equ SF_ARCH,    56    /* arch_frame */
.equ SV_RAX,     64
.equ SV_RBX,     72
.equ SV_RCX,     80    /* user RIP (clobbered by SYSCALL) */
.equ SV_RDX,     88
.equ SV_RBP,     96
.equ SV_RSI,     104
.equ SV_RDI,     112
.equ SV_R8,      120
.equ SV_R9,      128
.equ SV_R10,     136
.equ SV_R11,     144   /* user RFLAGS (clobbered by SYSCALL) */
.equ SV_R12,     152
.equ SV_R13,     160
.equ SV_R14,     168
.equ SV_R15,     176
.equ SV_USR_RSP, 184   /* user RSP (saved before stack switch) */
.equ IRET_RIP,   200
.equ IRET_CS,    208
.equ IRET_RFLAGS, 216
.equ IRET_RSP,   224
.equ IRET_SS,    232

.global syscall_entry
syscall_entry:
    /* SYSCALL clobbered RCX (→ user RIP) and R11 (→ user RFLAGS).
     * RSP is still user RSP. We need to save user RSP before switching.
     * Use RAX as scratch (it holds the syscall number, which we can
     * recover from the user RAX that SYSCALL doesn't change... wait,
     * SYSCALL puts the syscall number in RAX, and RAX was the syscall
     * number before SYSCALL. So RAX = syscall number. Good.
     *
     * We can't use any callee-saved register. We'll save user RSP
     * directly to the kernel stack after switching.
     *
     * But we need user RSP AFTER switching to kernel stack. So we
     * store it to a fixed global location temporarily.
     */
    /* Save user RSP to current_task->kernel_rsp temporarily (we'll
     * move it to the proper stack slot after switching stacks). */
    /* Actually, we can just push it onto the user stack... no, that's
     * unsafe. Let's use the approach: save user RSP in RAX temporarily
     * (clobbering the syscall number, but we can recover it from the
     * original RAX... no, SYSCALL doesn't save the original RAX).
     *
     * Actually, RAX IS the syscall number. SYSCALL doesn't modify RAX.
     * So we need to preserve both RAX (syscall nr) and RSP (user RSP).
     * We can't use R12-R15. We can't push to user stack.
     *
     * Solution: write user RSP to a fixed memory location. */
    mov [rip + saved_user_rsp], rsp
    /* Now RAX still holds the syscall number. Switch to kernel stack. */
    mov rsp, [rip + current_task]
    mov rsp, [rsp + TASK_KERNEL_STACK_TOP]
    sub rsp, FRAME_SIZE

    /* ---- Save all user GPRs ---- */
    mov [rsp + SV_RAX], rax      /* syscall number (will be overwritten with retval) */
    mov [rsp + SV_RBX], rbx
    mov [rsp + SV_RCX], rcx      /* user RIP */
    mov [rsp + SV_RDX], rdx
    mov [rsp + SV_RBP], rbp
    mov [rsp + SV_RSI], rsi
    mov [rsp + SV_RDI], rdi
    mov [rsp + SV_R8],  r8
    mov [rsp + SV_R9],  r9
    mov [rsp + SV_R10], r10
    mov [rsp + SV_R11], r11      /* user RFLAGS */
    mov [rsp + SV_R12], r12
    mov [rsp + SV_R13], r13
    mov [rsp + SV_R14], r14
    mov [rsp + SV_R15], r15
    /* Restore user RSP from the global and save it. */
    mov rax, [rip + saved_user_rsp]
    mov [rsp + SV_USR_RSP], rax

    /* ---- Build syscall_frame ---- */
    mov [rsp + SF_ARGS0], rdi
    mov [rsp + SF_ARGS1], rsi
    mov [rsp + SF_ARGS2], rdx
    mov [rsp + SF_ARGS3], r10
    mov [rsp + SF_ARGS4], r8
    mov [rsp + SF_ARGS5], r9
    /* nr = original RAX (syscall number). RAX was saved as SV_RAX
     * but may have been clobbered. Read it back. */
    mov rax, [rsp + SV_RAX]
    mov [rsp + SF_NR], rax
    mov qword ptr [rsp + SF_ARCH], 0

    /* ---- Build IRET frame ---- */
    mov rax, [rsp + SV_RCX]      /* user RIP */
    mov [rsp + IRET_RIP], rax
    mov qword ptr [rsp + IRET_CS], USER_CS
    mov rax, [rsp + SV_R11]      /* user RFLAGS */
    mov [rsp + IRET_RFLAGS], rax
    mov rax, [rsp + SV_USR_RSP]  /* user RSP */
    mov [rsp + IRET_RSP], rax
    mov qword ptr [rsp + IRET_SS], USER_DS

    /* ---- Call syscall_dispatch(nr, frame) ---- */
    mov rdi, [rsp + SF_NR]       /* syscall number */
    mov rsi, rsp                 /* frame pointer */
    call syscall_dispatch

    /* Return value in rax. Overwrite saved rax. */
    mov [rsp + SV_RAX], rax

    /* ---- Restore ALL GPRs ---- */
    mov rax, [rsp + SV_RAX]      /* return value */
    mov rbx, [rsp + SV_RBX]
    /* RCX: IRETQ doesn't set it, but user code shouldn't rely on it
     * after SYSCALL (it's documented as clobbered). Leave as-is. */
    mov rdx, [rsp + SV_RDX]
    mov rbp, [rsp + SV_RBP]
    mov rsi, [rsp + SV_RSI]
    mov rdi, [rsp + SV_RDI]
    mov r8,  [rsp + SV_R8]
    mov r9,  [rsp + SV_R9]
    mov r10, [rsp + SV_R10]
    /* R11: also clobbered by SYSCALL. Leave as-is. */
    mov r12, [rsp + SV_R12]
    mov r13, [rsp + SV_R13]
    mov r14, [rsp + SV_R14]
    mov r15, [rsp + SV_R15]

    /* ---- IRET back to user mode ---- */
    add rsp, IRET_RIP
    iretq

/* Temporary storage for user RSP during syscall entry. */
.data
saved_user_rsp: .quad 0
.text

/* -------- CR3 read/write -------- */
.global arch_read_page_table_root
arch_read_page_table_root:
    mov rax, cr3
    and rax, ~0xFFFull
    ret

.global arch_write_page_table_root
arch_write_page_table_root:
    mov cr3, rdi
    ret
