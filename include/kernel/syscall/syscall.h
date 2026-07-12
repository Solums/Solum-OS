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

/* Syscall numbers. Keep these stable — user programs hardcode them. */
#define SYS_WRITE     1
#define SYS_READ      2
#define SYS_EXIT      3
#define SYS_GETPID    4
#define SYS_YIELD     5
#define SYS_OPEN      6
#define SYS_CLOSE     7
#define SYS_LSEEK     8
#define SYS_FORK     12
#define SYS_WAIT     13
#define SYS_BRK      14
#define SYS_MMAP     15
#define SYS_MUNMAP   16
#define SYS_FLUSH    17
#define SYS_EXEC     18
#define SYS_GETCWD   19
#define SYS_CHDIR    20
#define SYS_READDIR  21
#define SYS_MKDIR    22
#define SYS_DUP2     23

/* Total number of syscalls. */
#define SYS_MAX      32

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

/* Main dispatcher. Returns the syscall return value. */
int64_t syscall_dispatch(uint64_t nr, struct syscall_frame *frame);

#endif /* SYSCALL_H */
