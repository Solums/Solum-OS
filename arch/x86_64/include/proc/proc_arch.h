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
 * Per-arch process context-switch interface.
 *
 * Each architecture implements:
 *
 *   arch_context_switch(task_t *prev, task_t *next)
 *       Save callee-saved regs + RSP to prev, load from next.
 *
 *   arch_task_enter_user(task_t *t)
 *       Drop from kernel mode to user mode for the first time.
 *       Loads the task's page table, sets TSS.rsp0, builds an IRET
 *       frame from t->user_rip/rsp/rflags, and IRETs.
 *
 *   arch_task_clone_page_table()
 *       Allocate a new top-level page table that shares the kernel
 *       half with the current one. Returns the physical address.
 *
 *   arch_task_map_user(phys_root, vaddr, paddr, count, flags)
 *       Map pages into a user address space.
 *
 *   arch_syscall_init()
 *       Install the syscall entry point (MSRs on x86_64, SCL on
 *       aarch64, stvec on riscv64).
 */

#ifndef PROC_ARCH_H
#define PROC_ARCH_H

#include <stdint.h>
#include <stdbool.h>

struct task;

/* Context switch: save prev's CPU state, load next's. */
void arch_context_switch(struct task *prev, struct task *next);

/* Drop to user mode for the first time. Does not return. */
void arch_task_enter_user(struct task *t) __attribute__((noreturn));

/* fork() child first-run trampoline. arch_context_switch "returns"
 * into this on the child's first scheduling. Reads the saved parent
 * register snapshot from the current task and IRETs to user mode
 * with RAX=0. Does not return. */
void arch_fork_child_return(void) __attribute__((noreturn));

/* Clone the kernel's page table root, keeping kernel-space entries
 * shared and zeroing user-space entries. Returns the physical root. */
uint64_t arch_task_clone_page_table(void);

/* Map `count` pages of physical memory `paddr` at virtual address
 * `vaddr` in the address space rooted at `phys_root`. */
bool arch_task_map_user(uint64_t phys_root, uint64_t vaddr, uint64_t paddr,
                        size_t count, uint32_t flags);

/* Read the current page-table root (CR3 on x86_64, satp on riscv64,
 * TTBR0/1 on aarch64). */
uint64_t arch_read_page_table_root(void);

/* Write the page-table root (switch address space). */
void arch_write_page_table_root(uint64_t root);

/* Set the kernel stack pointer for syscall/interrupt entry (TSS.rsp0
 * on x86_64, tp on riscv64, SP_EL0 on aarch64 — arch-specific). */
void arch_set_kernel_stack(void *stack_top);

/* Initialise the syscall entry mechanism. */
void arch_syscall_init(void);

/* Per-arch task creation hook: called after the generic task struct
 * is filled in, before the task is first scheduled. */
bool arch_task_setup(struct task *t);

/* Clone a user address space for fork(). Walks the source PML4 and
 * deep-copies every present user-space leaf page into fresh physical
 * frames. Returns the new PML4 physical address, or 0 on failure. */
uint64_t arch_task_fork_clone_address_space(uint64_t parent_phys_root);

/* Free an entire user address space: walk the PML4 user entries
 * (0..255), free every leaf physical page and every page-table page
 * (PDPT/PD/PT), then free the PML4 itself. Kernel-space entries
 * (256..511) are shared and NOT freed. Called from task_exit. */
void arch_task_free_address_space(uint64_t pml4_phys);

#endif /* PROC_ARCH_H */
