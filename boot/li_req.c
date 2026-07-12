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

#include "boot/li_req.h"
#include "boot/limine.h"

__attribute__((used, section(".limine_req"))) volatile struct limine_framebuffer_request framebuffer_request = {
    .id = LIMINE_FRAMEBUFFER_REQUEST,
    .revision = 0,
    .response = NULL
};

__attribute__((used, section(".limine_req"))) volatile struct limine_memmap_request memmap_request = {
    .id = LIMINE_MEMMAP_REQUEST,
    .revision = 0,
    .response = NULL
};

__attribute__((used, section(".limine_req"))) volatile struct limine_bootloader_info_request bootloader_info_request = {
    .id = LIMINE_BOOTLOADER_INFO_REQUEST,
    .revision = 0,
    .response = NULL
};

__attribute__((used, section(".limine_req"))) volatile struct limine_kernel_address_request kernel_address_request = {
    .id = LIMINE_KERNEL_ADDRESS_REQUEST,
    .revision = 0,
    .response = NULL
};

__attribute__((used, section(".limine_req"))) volatile struct limine_rsdp_request rsdp_request = {
    .id = LIMINE_RSDP_REQUEST,
    .revision = 0,
    .response = NULL
};

__attribute__((used, section(".limine_req"))) volatile struct limine_module_request module_request = {
    .id = LIMINE_MODULE_REQUEST,
    .revision = 0,
    .response = NULL
};

__attribute__((used, section(".limine_requests"))) volatile struct limine_kernel_file_request kernel_file_request = {
    .id       = LIMINE_KERNEL_FILE_REQUEST,
    .revision = 0,
    .response = 0,
};

/* Device Tree Blob — provided by Limine on aarch64 and riscv64.
 * On x86_64 the bootloader will not fill this in; the response stays NULL. */
__attribute__((used, section(".limine_req"))) volatile struct limine_dtb_request dtb_request = {
    .id = LIMINE_DTB_REQUEST,
    .revision = 0,
    .response = NULL
};

/* Boot hart id on RISC-V. Unused on other arches. */
__attribute__((used, section(".limine_req"))) volatile struct limine_riscv_bsp_hartid_request riscv_bsp_hartid_request = {
    .id = LIMINE_RISCV_BSP_HARTID_REQUEST,
    .revision = 0,
    .response = NULL
};

/* Higher-Half Direct Map: Limine maps ALL physical memory at this
 * virtual offset. This is how the kernel accesses physical pages
 * without having to map them individually. */
__attribute__((used, section(".limine_req"))) volatile struct limine_hhdm_request hhdm_request = {
    .id = LIMINE_HHDM_REQUEST,
    .revision = 0,
    .response = NULL
};

char *get_cmdline(void) {
    if (!kernel_file_request.response || !kernel_file_request.response->kernel_file) return NULL;
    return kernel_file_request.response->kernel_file->cmdline;
}

void *get_dtb(void) {
    if (!dtb_request.response) return NULL;
    return dtb_request.response->dtb_ptr;
}

uint64_t get_bsp_hartid(void) {
    if (!riscv_bsp_hartid_request.response) return 0;
    return riscv_bsp_hartid_request.response->bsp_hartid;
}

uint64_t get_hhdm_offset(void) {
    if (!hhdm_request.response) return 0;
    return hhdm_request.response->offset;
}
