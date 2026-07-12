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
 * aarch64 VMM backend.
 *
 * Limine hands us a working TTBR0_EL1 / TTBR1_EL1 pair on boot; we
 * keep Limine's tables and walk them with the standard ARMv8 4-level
 * 4K-granule scheme. vmm_map() walks the L0 -> L1 -> L2 -> L3 chain
 * and allocates new intermediate tables from the PMM as needed.
 *
 * MAIR_EL1 is preconfigured by Limine for typical attribute encodings;
 * we just need to know which attribute index corresponds to Normal,
 * Non-Cacheable, and Device-nGnRnE.
 */

#include <stdint.h>
#include "mm/vmm_arch.h"
#include "kernel/mm/vmm.h"
#include "kernel/mm/pmm.h"
#include "boot/li_req.h"
#include "libc/string.h"
#include "kernel/msg/printk.h"
#include "kernel/msg/logk.h"

#define VMM_KERNEL_POOL_BASE 0xFFFF000000000000ull
static uint64_t vmm_pool_next = VMM_KERNEL_POOL_BASE;

static inline uint64_t read_ttbr1(void) {
    uint64_t v;
    asm volatile("mrs %0, ttbr1_el1" : "=r"(v));
    return v;
}

static a64_pte_t *walk_pt(uint64_t va, bool allocate) {
    a64_pte_t *l0 = (a64_pte_t *)phys_to_virt(read_ttbr1() & A64_PTE_ADDR_MASK);
    if (!l0) return NULL;

    a64_pte_t *l0e = &l0[A64_L0_INDEX(va)];
    if (!(*l0e & A64_DESC_VALID)) {
        if (!allocate) return NULL;
        uint64_t page = pmm_alloc();
        if (page == PMM_INVALID_PAGE) return NULL;
        void *vp = phys_to_virt(page);
        if (!vp) return NULL;
        memset(vp, 0, PMM_PAGE_SIZE);
        *l0e = page | A64_DESC_VALID | A64_DESC_TABLE;
    }
    a64_pte_t *l1 = (a64_pte_t *)phys_to_virt(*l0e & A64_PTE_ADDR_MASK);
    if (!l1) return NULL;

    a64_pte_t *l1e = &l1[A64_L1_INDEX(va)];
    if (!(*l1e & A64_DESC_VALID)) {
        if (!allocate) return NULL;
        uint64_t page = pmm_alloc();
        if (page == PMM_INVALID_PAGE) return NULL;
        void *vp = phys_to_virt(page);
        if (!vp) return NULL;
        memset(vp, 0, PMM_PAGE_SIZE);
        *l1e = page | A64_DESC_VALID | A64_DESC_TABLE;
    }
    a64_pte_t *l2 = (a64_pte_t *)phys_to_virt(*l1e & A64_PTE_ADDR_MASK);
    if (!l2) return NULL;

    a64_pte_t *l2e = &l2[A64_L2_INDEX(va)];
    if (!(*l2e & A64_DESC_VALID)) {
        if (!allocate) return NULL;
        uint64_t page = pmm_alloc();
        if (page == PMM_INVALID_PAGE) return NULL;
        void *vp = phys_to_virt(page);
        if (!vp) return NULL;
        memset(vp, 0, PMM_PAGE_SIZE);
        *l2e = page | A64_DESC_VALID | A64_DESC_TABLE;
    }
    a64_pte_t *l3 = (a64_pte_t *)phys_to_virt(*l2e & A64_PTE_ADDR_MASK);
    if (!l3) return NULL;

    return &l3[A64_L3_INDEX(va)];
}

static uint64_t flags_to_a64(uint32_t flags) {
    uint64_t pte = A64_DESC_VALID | A64_DESC_PAGE | A64_PTE_AF | A64_PTE_SH_IS;
    if (flags & VMM_MAP_WRITE) pte |= A64_PTE_AP_RW;
    if (flags & VMM_MAP_USER)  pte |= A64_PTE_AP_USER;
    if (!(flags & VMM_MAP_EXEC)) pte |= A64_PTE_UXN | A64_PTE_PXN;
    if (flags & VMM_MAP_DEVICE) {
        pte |= ((uint64_t)A64_ATTR_DEVICE << 2);
    } else if (flags & VMM_MAP_NC) {
        pte |= ((uint64_t)A64_ATTR_NORMAL_NC << 2);
    } else {
        pte |= ((uint64_t)A64_ATTR_NORMAL << 2);
    }
    return pte;
}

void vmm_init(void) {
    /* Configure MAIR_EL1 with the attributes we reference above.
     * Limine may already have a different layout; we override it
     * explicitly so our flag mapping is correct. */
    uint64_t mair = 0;
    /* Attr 0: Normal, Outer Writeback, Inner Writeback */
    mair |= ((uint64_t)0xFFu << 0);
    /* Attr 1: Normal, Non-Cacheable */
    mair |= ((uint64_t)0x44u << 8);
    /* Attr 2: Device-nGnRnE */
    mair |= ((uint64_t)0x00u << 16);
    asm volatile("msr mair_el1, %0" : : "r"(mair) : "memory");
    asm volatile("isb" ::: "memory");

    logk(KERN_INFO "VMM: aarch64 EL1 paging active (4K granule, 48-bit VA)\n");
}

bool vmm_map(uint64_t virt, uint64_t phys, size_t count, uint32_t flags) {
    uint64_t pte_flags = flags_to_a64(flags);
    for (size_t i = 0; i < count; i++) {
        uint64_t va = virt + i * PMM_PAGE_SIZE;
        uint64_t pa = phys + i * PMM_PAGE_SIZE;
        a64_pte_t *pte = walk_pt(va, true);
        if (!pte) return false;
        *pte = (pa & A64_PTE_ADDR_MASK) | pte_flags;
    }
    /* Single TLB flush after the batch. */
    asm volatile("tlbi alle1is; dsb ish; isb" ::: "memory");
    return true;
}

bool vmm_unmap(uint64_t virt, size_t count) {
    for (size_t i = 0; i < count; i++) {
        uint64_t va = virt + i * PMM_PAGE_SIZE;
        a64_pte_t *pte = walk_pt(va, false);
        if (!pte) continue;
        *pte = 0;
    }
    asm volatile("tlbi alle1is; dsb ish; isb" ::: "memory");
    return true;
}

uint64_t vmm_translate(uint64_t virt) {
    a64_pte_t *pte = walk_pt(virt, false);
    if (!pte || !(*pte & A64_DESC_VALID)) return (uint64_t)-1;
    return (*pte & A64_PTE_ADDR_MASK) | (virt & 0xFFFull);
}

uint64_t vmm_alloc_page(uint32_t flags) {
    uint64_t phys = pmm_alloc();
    if (phys == PMM_INVALID_PAGE) return 0;
    uint64_t virt = vmm_pool_next;
    vmm_pool_next += PMM_PAGE_SIZE;
    if (!vmm_map(virt, phys, 1, flags)) {
        pmm_free(phys);
        return 0;
    }
    return virt;
}

void vmm_free_page(uint64_t virt) {
    uint64_t phys = vmm_translate(virt);
    if (phys == (uint64_t)-1) return;
    vmm_unmap(virt, 1);
    pmm_free(phys);
}
