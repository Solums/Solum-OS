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

#ifndef LI_REQ_H
#define LI_REQ_H

#include <stddef.h>
#include <stdint.h>
#include "boot/limine.h"

extern volatile struct limine_framebuffer_request framebuffer_request;
extern volatile struct limine_memmap_request memmap_request;
extern volatile struct limine_bootloader_info_request bootloader_info_request;
extern volatile struct limine_kernel_address_request kernel_address_request;
extern volatile struct limine_rsdp_request rsdp_request;
extern volatile struct limine_module_request module_request;
extern volatile struct limine_kernel_file_request kernel_file_request;
extern volatile struct limine_dtb_request dtb_request;
extern volatile struct limine_riscv_bsp_hartid_request riscv_bsp_hartid_request;
extern volatile struct limine_hhdm_request hhdm_request;

char *get_cmdline(void);

/* Returns the DTB pointer handed over by Limine, or NULL if the
 * bootloader did not provide one (e.g. on x86_64). */
void *get_dtb(void);

/* Returns the boot hart id on RISC-V, 0 otherwise. */
uint64_t get_bsp_hartid(void);

/* Returns the HHDM (Higher-Half Direct Map) virtual offset, or 0 if
 * Limine did not provide one. All physical memory is mapped at
 * (physical_addr + hhdm_offset) in the kernel's virtual address space. */
uint64_t get_hhdm_offset(void);

/* Convert a physical address to a kernel-virtual pointer via the HHDM.
 * Returns NULL if the HHDM is not available. */
static inline void *phys_to_virt(uint64_t phys) {
    extern volatile struct limine_hhdm_request hhdm_request;
    if (!hhdm_request.response) return NULL;
    return (void *)(phys + hhdm_request.response->offset);
}

/* Convert a kernel-virtual HHDM pointer back to its physical address. */
static inline uint64_t virt_to_phys(void *virt) {
    extern volatile struct limine_hhdm_request hhdm_request;
    if (!hhdm_request.response) return 0;
    return (uint64_t)virt - hhdm_request.response->offset;
}

#endif
