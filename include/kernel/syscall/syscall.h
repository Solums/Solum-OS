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
 * Syscall numbers and dispatch.
 *
 * The syscall ABI on x86_64:
 *   syscall number in rax
 *   args 1-6 in rdi, rsi, rdx, r10, r8, r9
 *   return value in rax
 *
 * On aarch64:
 *   syscall number in x8
 *   args 1-6 in x0-x5
 *   return value in x0
 *
 * On riscv64:
 *   syscall number in a7
 *   args 1-6 in a0-a5
 *   return value in a0
 *
 * All three architectures route into the same C dispatcher
 * (syscall_dispatch), which takes the number and a saved-frame pointer.
 */

#ifndef SYSCALL_H
#define SYSCALL_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

/* Syscall numbers. Keep these stable — user programs hardcode them. */
#define SYS_WRITE       1
#define SYS_READ        2
#define SYS_EXIT        3
#define SYS_GETPID      4
#define SYS_YIELD       5
#define SYS_OPEN        6
#define SYS_CLOSE       7
#define SYS_LSEEK       8
#define SYS_FORK       12
#define SYS_WAIT       13
#define SYS_BRK       14
#define SYS_MMAP      15
#define SYS_MUNMAP    16
#define SYS_FLUSH     17
#define SYS_EXEC      18
#define SYS_GETCWD    19
#define SYS_CHDIR     20
#define SYS_READDIR   21
#define SYS_MKDIR     22
#define SYS_DUP2      23
/* --- New in 1.0-beta.1: Linux 1.0 parity surface --- */
#define SYS_UNLINK    24
#define SYS_STAT      25
#define SYS_FSTAT     26
#define SYS_UNAME     27
#define SYS_TIME      28
#define SYS_GETTIMEOFDAY 29
#define SYS_PIPE      30
#define SYS_DUP       31
#define SYS_GETUID    32
#define SYS_SETUID    33
#define SYS_GETGID    34
#define SYS_SETGID    35
#define SYS_KILL      36
#define SYS_SIGNAL    37   /* sigaction-like: install a handler */
#define SYS_ALARM     38
#define SYS_WAITPID   39
#define SYS_CHMOD     40
#define SYS_HOSTNAME  41   /* gethostname/sethostname depending on args */
#define SYS_ENV_GET   42   /* get env var by name */
#define SYS_ENV_SET   43   /* set env var */
#define SYS_REBOOT    44
#define SYS_GETPPID   45
#define SYS_SBRK      46   /* legacy sbrk(increment) — wraps brk */

/* Total number of syscalls. */
#define SYS_MAX      64

/* The saved register frame passed to syscall_dispatch. This is an
 * architecture-independent view; the per-arch entry stub translates
 * between the hardware frame and this struct. */
struct syscall_frame {
    uint64_t args[6];   /* rdi/a0/x0..r9/a5/x5 */
    uint64_t nr;        /* syscall number (original rax/a7/x8) */
    /* The per-arch entry stub may also save the full trap frame for
     * inspection (e.g. user RIP). We keep a pointer to it. */
    void *arch_frame;
};

/* Arch-saved GPR + IRET frame for x86_64 syscall entry. The asm stub
 * lays this out immediately below the syscall_frame on the kernel stack.
 * Used by fork() to snapshot the parent's user-mode state so the child
 * can IRET back into the same instruction with RAX=0. */
struct x86_syscall_regs {
    uint64_t rax;
    uint64_t rbx;
    uint64_t rcx;   /* user RIP (clobbered by SYSCALL) */
    uint64_t rdx;
    uint64_t rbp;
    uint64_t rsi;
    uint64_t rdi;
    uint64_t r8;
    uint64_t r9;
    uint64_t r10;
    uint64_t r11;   /* user RFLAGS (clobbered by SYSCALL) */
    uint64_t r12;
    uint64_t r13;
    uint64_t r14;
    uint64_t r15;
    uint64_t user_rsp;
    /* IRET frame follows in memory but is accessed by offset from
     * the stub; we don't need to mirror it here because fork reads
     * user RIP / RFLAGS / RSP from the slots above. */
};

/* Main dispatcher. Returns the syscall return value. */
int64_t syscall_dispatch(uint64_t nr, struct syscall_frame *frame);

/* -------- User-pointer validation --------
 *
 * Every syscall that takes a pointer from user space must validate it
 * with is_user_ptr() before dereferencing. This prevents the kernel
 * from reading/writing kernel memory via a malicious user pointer.
 *
 * User space occupies [0, USER_STACK_TOP). The kernel lives in the
 * higher half (0xFFFF800000000000+). Any pointer in the kernel range
 * or above USER_STACK_TOP is rejected.
 *
 * is_user_ptr(p, len) checks that [p, p+len) is entirely in user range.
 */
#define USER_ADDR_MAX  0x7FFFFFE00000ull
bool is_user_ptr(const void *p, size_t len);

/* copy_from_user: safely copy `len` bytes from user `src` to kernel
 * `dst`. Returns 0 on success, -1 on failure. */
int copy_from_user(void *dst, const void *src, size_t len);

/* copy_to_user: safely copy `len` bytes from kernel `src` to user
 * `dst`. Returns 0 on success, -1 on failure. */
int copy_to_user(void *dst, const void *src, size_t len);

#endif /* SYSCALL_H */
