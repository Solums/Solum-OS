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
 * Virtual Memory Manager (VMM).
 *
 * Per-arch paging backends implement:
 *
 *   - vmm_arch_init()           : create the kernel's address space
 *   - vmm_arch_map(vaddr, paddr, flags) : install a mapping
 *   - vmm_arch_unmap(vaddr)     : remove a mapping
 *   - vmm_arch_translate(vaddr) : return the mapped physical address
 *
 * The public API is arch-independent and uses the VMM_MAP_* flags
 * below. Backends translate them into the right PTE bits.
 */

#ifndef VMM_H
#define VMM_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define PMM_PAGE_SIZE 4096u

/* Page protection flags. */
#define VMM_MAP_READ   (1u << 0)
#define VMM_MAP_WRITE  (1u << 1)
#define VMM_MAP_EXEC   (1u << 2)
#define VMM_MAP_USER   (1u << 3)
#define VMM_MAP_DEVICE (1u << 4)  /* uncached / device memory        */
#define VMM_MAP_NC     (1u << 5)  /* uncached normal memory          */

#define VMM_PROT_KERNEL_RW (VMM_MAP_READ | VMM_MAP_WRITE)
#define VMM_PROT_KERNEL_RX (VMM_MAP_READ | VMM_MAP_EXEC)
#define VMM_PROT_KERNEL_RO (VMM_MAP_READ)

/**
 * vmm_init - initialise the kernel address space. This sets up the
 * higher-half mapping that the kernel itself uses; after this call
 * the kernel can allocate fresh virtual pages with vmm_alloc_page().
 */
void vmm_init(void);

/**
 * vmm_map - map `count` pages of physical memory at `phys` to virtual
 * address `virt` with the given protection flags. Returns true on
 * success.
 */
bool vmm_map(uint64_t virt, uint64_t phys, size_t count, uint32_t flags);

/**
 * vmm_unmap - remove a mapping. The underlying physical pages are NOT
 * returned to the PMM; callers must do that explicitly via pmm_free().
 */
bool vmm_unmap(uint64_t virt, size_t count);

/**
 * vmm_translate - returns the physical address mapped at `virt`, or
 * (uint64_t)-1 if not present.
 */
uint64_t vmm_translate(uint64_t virt);

/**
 * vmm_alloc_page - allocate one physical page via the PMM and map it
 * at a free kernel virtual address. Returns the virtual address, or
 * 0 on failure.
 */
uint64_t vmm_alloc_page(uint32_t flags);

/**
 * vmm_free_page - unmap and free a page previously allocated by
 * vmm_alloc_page().
 */
void vmm_free_page(uint64_t virt);

#endif
