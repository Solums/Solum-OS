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
 * Physical Memory Manager (PMM).
 *
 * The PMM owns a bitmap covering all of physical RAM. Each bit tracks
 * one 4 KiB page: 0 = free, 1 = allocated. The bitmap is laid down
 * once at boot from the Limine memory map, marking every usable region
 * as free and every reserved/reclaimable/kernel region as in-use.
 *
 * Allocator strategy: linear first-fit scan from the last allocation
 * point. Good enough for a boot-time kernel; we can swap in a buddy
 * allocator later without changing the public API.
 *
 * On aarch64 and riscv64 the device tree's memory nodes are also
 * consulted so the bitmap reflects the true top-of-RAM (Limine
 * normally does this for us, but the DTB is the authoritative source
 * when Limine's memmap is sparse).
 */

#ifndef PMM_H
#define PMM_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define PMM_PAGE_SIZE 4096u
#define PMM_PAGE_SHIFT 12

/* Opaque handle. Callers must always check for PMM_INVALID_PAGE. */
#define PMM_INVALID_PAGE ((uint64_t)(-1))

/**
 * pmm_init - build the page bitmap from the Limine memmap and the
 * device tree. Must be called once before any pmm_alloc/free.
 */
void pmm_init(void);

/**
 * pmm_alloc - allocate one 4 KiB physical page. Returns the physical
 * address of the page, or PMM_INVALID_PAGE if out of memory.
 */
uint64_t pmm_alloc(void);

/**
 * pmm_alloc_range - allocate `count` physically-contiguous pages.
 * Returns the physical address of the first page, or PMM_INVALID_PAGE.
 */
uint64_t pmm_alloc_range(size_t count);

/**
 * pmm_free - release one page.
 */
void pmm_free(uint64_t phys);

/**
 * pmm_free_range - release `count` pages starting at `phys`.
 */
void pmm_free_range(uint64_t phys, size_t count);

/**
 * pmm_stats - return the total/free page counts.
 */
struct pmm_stats {
    uint64_t total_pages;
    uint64_t free_pages;
    uint64_t used_pages;
};
struct pmm_stats pmm_stats(void);

/**
 * pmm_total_bytes / pmm_free_bytes — convenience wrappers.
 */
uint64_t pmm_total_bytes(void);
uint64_t pmm_free_bytes(void);

#endif
