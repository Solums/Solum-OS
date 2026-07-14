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
 * riscv64 per-arch process support — stubs.
 *
 * The riscv64 port is not yet complete. These stubs let the kernel
 * compile and link; they will be replaced with real implementations.
 */

#include <stdint.h>
#include <stdbool.h>
#include "proc/proc_arch.h"
#include "kernel/proc/proc.h"
#include "kernel/msg/logk.h"

void arch_set_kernel_stack(void *stack_top) {
    (void)stack_top;
}

uint64_t arch_task_clone_page_table(void) {
    logk(KERN_ERR "PROC: arch_task_clone_page_table not implemented on riscv64\n");
    return 0;
}

bool arch_task_map_user(uint64_t phys_root, uint64_t vaddr, uint64_t paddr,
                        size_t count, uint32_t flags) {
    (void)phys_root; (void)vaddr; (void)paddr; (void)count; (void)flags;
    return false;
}

void arch_syscall_init(void) {
    logk(KERN_ERR "PROC: arch_syscall_init not implemented on riscv64\n");
}

bool arch_task_setup(struct task *t) {
    (void)t;
    return true;
}

uint64_t arch_task_fork_clone_address_space(uint64_t parent_phys_root) {
    (void)parent_phys_root;
    return 0;
}

void arch_fork_child_return(void) {
    logk(KERN_ERR "PROC: arch_fork_child_return not implemented on riscv64\n");
    for (;;);
}

void arch_task_free_address_space(uint64_t root) {
    (void)root;
}
