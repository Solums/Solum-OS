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
 * IMPORTANT: Limine's memmap gives us PHYSICAL addresses. We must
 * convert them to virtual addresses via phys_to_virt() (which adds
 * the Limine HHDM offset) before dereferencing. Writing directly to
 * a physical address as if it were a virtual pointer will fault
 * because Limine does NOT identity-map all of physical memory.
 *
 * CRITICAL: The bitmap must NOT be placed in the first 1 MiB of
 * physical memory. That region contains BIOS data, IVT, BDA, EBDA,
 * and other firmware structures. Even though Limine may mark some of
 * it as "usable", the HHDM mapping may not cover address 0 reliably,
 * and writing there can corrupt firmware structures or trigger faults
 * before the IDT is installed (causing triple faults → reboot).
 */

#include <stdint.h>
#include "kernel/mm/pmm.h"
#include "boot/li_req.h"
#include "boot/limine.h"
#include "kernel/devtree/fdt.h"
#include "kernel/msg/printk.h"
#include "kernel/msg/logk.h"
#include "libc/string.h"

/* The bitmap covers the whole physical address space up to the highest
 * usable page. The bitmap itself is allocated from the first usable
 * region large enough to hold it; we never free that region. */
static uint8_t  *pmm_bitmap    = NULL;
static uint64_t  pmm_bitmap_bytes = 0;
static uint64_t  pmm_total_pages = 0;
static uint64_t  pmm_free_pages  = 0;
static uint64_t  pmm_last_scan   = 0;   /* hint for first-fit search */

/* Physical address of the bitmap (for reserving it in the bitmap itself). */
static uint64_t  pmm_bitmap_phys = 0;

/* Don't use physical memory below this address for the bitmap or for
 * allocations. The first 1 MiB contains BIOS/firmware structures. */
#define PMM_MIN_SAFE_PHYS  0x100000ULL   /* 1 MiB */

/* Limine memmap types we care about. */
#ifndef LIMINE_MEMMAP_USABLE
#define LIMINE_MEMMAP_USABLE            0
#endif
#ifndef LIMINE_MEMMAP_RESERVED
#define LIMINE_MEMMAP_RESERVED          1
#endif
#ifndef LIMINE_MEMMAP_ACPI_RECLAIMABLE
#define LIMINE_MEMMAP_ACPI_RECLAIMABLE  2
#endif
#ifndef LIMINE_MEMMAP_ACPI_NVS
#define LIMINE_MEMMAP_ACPI_NVS          3
#endif
#ifndef LIMINE_MEMMAP_BAD_MEMORY
#define LIMINE_MEMMAP_BAD_MEMORY        4
#endif
#ifndef LIMINE_MEMMAP_BOOTLOADER_RECLAIMABLE
#define LIMINE_MEMMAP_BOOTLOADER_RECLAIMABLE 5
#endif
#ifndef LIMINE_MEMMAP_KERNEL_AND_MODULES
#define LIMINE_MEMMAP_KERNEL_AND_MODULES 6
#endif
#ifndef LIMINE_MEMMAP_FRAMEBUFFER
#define LIMINE_MEMMAP_FRAMEBUFFER       7
#endif

static inline void bm_set(uint64_t page) {
    pmm_bitmap[page / 8] |= (uint8_t)(1u << (page % 8));
}
static inline void bm_clear(uint64_t page) {
    pmm_bitmap[page / 8] &= (uint8_t)~(1u << (page % 8));
}
static inline bool bm_test(uint64_t page) {
    return (pmm_bitmap[page / 8] & (uint8_t)(1u << (page % 8))) != 0;
}

static uint64_t highest_usable_page(void) {
    uint64_t max_page = 0;
    if (memmap_request.response) {
        for (uint64_t i = 0; i < memmap_request.response->entry_count; i++) {
            struct limine_memmap_entry *e = memmap_request.response->entries[i];
            if (e->type != LIMINE_MEMMAP_USABLE) continue;
            uint64_t end = e->base + e->length;
            uint64_t end_page = end / PMM_PAGE_SIZE;
            if (end_page > max_page) max_page = end_page;
        }
    }
    /* Cross-check with the DTB on aarch64/riscv64. */
    size_t idx = 0;
    for (;;) {
        uint64_t a, s;
        if (!fdt_iterate_memory(idx, &a, &s)) break;
        uint64_t end_page = (a + s) / PMM_PAGE_SIZE;
        if (end_page > max_page) max_page = end_page;
        idx++;
    }
    return max_page;
}

void pmm_init(void) {
    uint64_t max_page = highest_usable_page();
    pmm_total_pages = max_page;
    pmm_bitmap_bytes = (max_page + 7) / 8;
    pmm_free_pages = 0;

    if (max_page == 0) {
        logk(KERN_ERR "PMM: no usable memory detected\n");
        return;
    }

    /* Verify the HHDM is available — we need it to access physical
     * memory by virtual address. */
    if (!hhdm_request.response) {
        logk(KERN_EMERG "PMM: FATAL — no HHDM response from Limine\n");
        return;
    }

    logk(KERN_INFO "PMM: %llu pages total, bitmap needs %llu bytes, HHDM offset=%lX\n",
           (unsigned long long)max_page,
           (unsigned long long)pmm_bitmap_bytes,
           (unsigned long long)hhdm_request.response->offset);

    /* Find a usable physical region big enough for the bitmap.
     * Skip the first 1 MiB to avoid BIOS/firmware structures. */
    uint64_t bitmap_phys = 0;
    if (memmap_request.response) {
        for (uint64_t i = 0; i < memmap_request.response->entry_count; i++) {
            struct limine_memmap_entry *e = memmap_request.response->entries[i];
            if (e->type != LIMINE_MEMMAP_USABLE) continue;

            /* Calculate the usable portion of this region above 1 MiB. */
            uint64_t region_start = e->base;
            uint64_t region_end   = e->base + e->length;
            if (region_start < PMM_MIN_SAFE_PHYS) {
                region_start = PMM_MIN_SAFE_PHYS;
            }
            if (region_start >= region_end) continue;
            uint64_t region_len = region_end - region_start;

            if (region_len >= pmm_bitmap_bytes) {
                bitmap_phys = region_start;
                logk(KERN_DEBUG "PMM: bitmap placed at phys %lX (region %lX..%lX)\n",
                       (unsigned long long)bitmap_phys,
                       (unsigned long long)e->base,
                       (unsigned long long)(e->base + e->length));
                break;
            }
        }
    }
    if (bitmap_phys == 0) {
        logk(KERN_ERR "PMM: cannot place bitmap (%llu bytes) — PMM disabled\n",
               (unsigned long long)pmm_bitmap_bytes);
        return;
    }

    /* Convert physical → virtual via HHDM. This is the critical fix:
     * we must not dereference the physical address directly. */
    pmm_bitmap_phys = bitmap_phys;
    pmm_bitmap = (uint8_t *)phys_to_virt(bitmap_phys);
    if (!pmm_bitmap) {
        logk(KERN_ERR "PMM: phys_to_virt failed for bitmap\n");
        return;
    }

    logk(KERN_DEBUG "PMM: bitmap virtual address %p, clearing %llu bytes...\n",
           pmm_bitmap, (unsigned long long)pmm_bitmap_bytes);

    /* Start with every page marked as in-use (reserved). */
    memset(pmm_bitmap, 0xFF, (size_t)pmm_bitmap_bytes);

    logk(KERN_DEBUG "PMM: bitmap initialised, marking usable pages...\n");

    /* Mark usable pages free. */
    if (memmap_request.response) {
        for (uint64_t i = 0; i < memmap_request.response->entry_count; i++) {
            struct limine_memmap_entry *e = memmap_request.response->entries[i];
            if (e->type != LIMINE_MEMMAP_USABLE) continue;
            uint64_t start_page = e->base / PMM_PAGE_SIZE;
            uint64_t end_page   = (e->base + e->length) / PMM_PAGE_SIZE;
            for (uint64_t p = start_page; p < end_page && p < pmm_total_pages; p++) {
                bm_clear(p);
                pmm_free_pages++;
            }
        }
    }

    /* Reserve the bitmap itself. */
    uint64_t bm_start_page = pmm_bitmap_phys / PMM_PAGE_SIZE;
    uint64_t bm_pages = (pmm_bitmap_bytes + PMM_PAGE_SIZE - 1) / PMM_PAGE_SIZE;
    for (uint64_t p = bm_start_page; p < bm_start_page + bm_pages; p++) {
        if (p < pmm_total_pages && !bm_test(p)) {
            bm_set(p);
            pmm_free_pages--;
        }
    }

    /* Reserve DTB-reported reserved-memory regions (aarch64/riscv64). */
    size_t ri = 0;
    for (;;) {
        uint64_t a, s;
        if (!fdt_iterate_resvmem(ri, &a, &s)) break;
        uint64_t start_page = a / PMM_PAGE_SIZE;
        uint64_t end_page   = (a + s) / PMM_PAGE_SIZE;
        for (uint64_t p = start_page; p < end_page && p < pmm_total_pages; p++) {
            if (!bm_test(p)) {
                bm_set(p);
                pmm_free_pages--;
            }
        }
        ri++;
    }

    logk(KERN_INFO "PMM: %llu pages total, %llu free (%llu MiB usable)\n",
           (unsigned long long)pmm_total_pages,
           (unsigned long long)pmm_free_pages,
           (unsigned long long)(pmm_free_pages * PMM_PAGE_SIZE / (1024 * 1024)));
}

uint64_t pmm_alloc(void) {
    if (!pmm_bitmap) return PMM_INVALID_PAGE;
    for (uint64_t i = 0; i < pmm_total_pages; i++) {
        uint64_t p = (pmm_last_scan + i) % pmm_total_pages;
        /* Never allocate from the first 1 MiB. */
        if (p * PMM_PAGE_SIZE < PMM_MIN_SAFE_PHYS) continue;
        if (!bm_test(p)) {
            bm_set(p);
            pmm_free_pages--;
            pmm_last_scan = p + 1;
            return p * PMM_PAGE_SIZE;
        }
    }
    return PMM_INVALID_PAGE;
}

uint64_t pmm_alloc_range(size_t count) {
    if (!pmm_bitmap || count == 0) return PMM_INVALID_PAGE;
    for (uint64_t start = 0; start + count <= pmm_total_pages; start++) {
        /* Never allocate from the first 1 MiB. */
        if (start * PMM_PAGE_SIZE < PMM_MIN_SAFE_PHYS) {
            start = PMM_MIN_SAFE_PHYS / PMM_PAGE_SIZE;
            continue;
        }
        bool ok = true;
        for (size_t i = 0; i < count; i++) {
            if (bm_test(start + i)) { ok = false; start += i; break; }
        }
        if (ok) {
            for (size_t i = 0; i < count; i++) {
                bm_set(start + i);
                pmm_free_pages--;
            }
            pmm_last_scan = start + count;
            return start * PMM_PAGE_SIZE;
        }
    }
    return PMM_INVALID_PAGE;
}

void pmm_free(uint64_t phys) {
    if (!pmm_bitmap || phys == PMM_INVALID_PAGE) return;
    uint64_t page = phys / PMM_PAGE_SIZE;
    if (page >= pmm_total_pages) return;
    if (bm_test(page)) {
        bm_clear(page);
        pmm_free_pages++;
    }
}

void pmm_free_range(uint64_t phys, size_t count) {
    for (size_t i = 0; i < count; i++) {
        pmm_free(phys + i * PMM_PAGE_SIZE);
    }
}

struct pmm_stats pmm_stats(void) {
    struct pmm_stats s;
    s.total_pages = pmm_total_pages;
    s.free_pages  = pmm_free_pages;
    s.used_pages  = pmm_total_pages - pmm_free_pages;
    return s;
}

uint64_t pmm_total_bytes(void) { return pmm_total_pages * PMM_PAGE_SIZE; }
uint64_t pmm_free_bytes(void)  { return pmm_free_pages * PMM_PAGE_SIZE; }
