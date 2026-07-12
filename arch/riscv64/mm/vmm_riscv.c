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
 * riscv64 VMM backend (Sv39).
 *
 * Limine sets up a working satp on boot; we walk the L1 -> L2 -> L3
 * chain. Sv39 has 39-bit virtual addresses, 27-bit physical (PPN in
 * PTE), 4 KiB leaf pages.
 *
 * The free-kernel-VA pool starts at 0xFFFFFFC000000000, just below the
 * Limine higher-half kernel image.
 */

#include <stdint.h>
#include "mm/vmm_arch.h"
#include "kernel/mm/vmm.h"
#include "kernel/mm/pmm.h"
#include "libc/string.h"
#include "boot/li_req.h"
#include "kernel/msg/printk.h"
#include "kernel/msg/logk.h"

#define VMM_KERNEL_POOL_BASE 0xFFFFFFC000000000ull
static uint64_t vmm_pool_next = VMM_KERNEL_POOL_BASE;

static inline uint64_t read_satp(void) {
    uint64_t v;
    asm volatile("csrr %0, satp" : "=r"(v));
    return v;
}

/* satp mode field: bit 63 = SV39 (1) / SV48 (2) / bare (0). The PPN
 * is in bits [0:43]. */
#define RV_SATP_MODE_SV39 (1ull << 63)
#define RV_SATP_PPN_MASK  0x00000FFFFFFFFFFFull

static rv_pte_t *walk_pt(uint64_t va, bool allocate) {
    uint64_t satp = read_satp();
    uint64_t ppn = satp & RV_SATP_PPN_MASK;
    rv_pte_t *l1 = (rv_pte_t *)phys_to_virt(ppn << 12);
    if (!l1) return NULL;

    rv_pte_t *l1e = &l1[RV_L1_INDEX(va)];
    if (!(*l1e & RV_PTE_V)) {
        if (!allocate) return NULL;
        uint64_t page = pmm_alloc();
        if (page == PMM_INVALID_PAGE) return NULL;
        void *vp = phys_to_virt(page);
        if (!vp) return NULL;
        memset(vp, 0, PMM_PAGE_SIZE);
        *l1e = (RV_PTE_TABLE) | ((page >> 12) << 10);
    } else if ((*l1e & (RV_PTE_R | RV_PTE_W | RV_PTE_X)) != 0) {
        /* Leaf at L1 = 1 GiB huge page. Can't subdivide. */
        return NULL;
    }
    rv_pte_t *l2 = (rv_pte_t *)phys_to_virt((*l1e >> 10) << 12);
    if (!l2) return NULL;

    rv_pte_t *l2e = &l2[RV_L2_INDEX(va)];
    if (!(*l2e & RV_PTE_V)) {
        if (!allocate) return NULL;
        uint64_t page = pmm_alloc();
        if (page == PMM_INVALID_PAGE) return NULL;
        void *vp = phys_to_virt(page);
        if (!vp) return NULL;
        memset(vp, 0, PMM_PAGE_SIZE);
        *l2e = (RV_PTE_TABLE) | ((page >> 12) << 10);
    } else if ((*l2e & (RV_PTE_R | RV_PTE_W | RV_PTE_X)) != 0) {
        /* Leaf at L2 = 2 MiB huge page. */
        return NULL;
    }
    rv_pte_t *l3 = (rv_pte_t *)phys_to_virt((*l2e >> 10) << 12);
    if (!l3) return NULL;

    return &l3[RV_L3_INDEX(va)];
}

static uint64_t flags_to_rv(uint32_t flags) {
    uint64_t pte = RV_PTE_V | RV_PTE_A | RV_PTE_D;
    pte |= RV_PTE_R;  /* always readable */
    if (flags & VMM_MAP_WRITE) pte |= RV_PTE_W;
    if (flags & VMM_MAP_EXEC)  pte |= RV_PTE_X;
    if (flags & VMM_MAP_USER)  pte |= RV_PTE_U;
    if (flags & VMM_MAP_DEVICE) pte |= RV_PTE_PBMT_IO;
    else if (flags & VMM_MAP_NC) pte |= RV_PTE_PBMT_NC;
    return pte;
}

void vmm_init(void) {
    logk(KERN_INFO "VMM: riscv64 Sv39 paging active\n");
}

bool vmm_map(uint64_t virt, uint64_t phys, size_t count, uint32_t flags) {
    uint64_t pte_flags = flags_to_rv(flags);
    for (size_t i = 0; i < count; i++) {
        uint64_t va = virt + i * PMM_PAGE_SIZE;
        uint64_t pa = phys + i * PMM_PAGE_SIZE;
        rv_pte_t *pte = walk_pt(va, true);
        if (!pte) return false;
        *pte = ((pa >> 12) << 10) | pte_flags;
    }
    if (count == 1) {
        /* Single-page map: targeted sfence is much cheaper than a
         * global flush. The rs2=zero form means "any ASID". */
        asm volatile("sfence.vma %0, zero" : : "r"(virt) : "memory");
    } else {
        asm volatile("sfence.vma zero, zero" ::: "memory");
    }
    return true;
}

bool vmm_unmap(uint64_t virt, size_t count) {
    for (size_t i = 0; i < count; i++) {
        uint64_t va = virt + i * PMM_PAGE_SIZE;
        rv_pte_t *pte = walk_pt(va, false);
        if (!pte) continue;
        *pte = 0;
        /* Per-page sfence for unmaps — these tend to be rare and
         * isolated, so targeted is the right choice. */
        asm volatile("sfence.vma %0, zero" : : "r"(va) : "memory");
    }
    return true;
}

uint64_t vmm_translate(uint64_t virt) {
    rv_pte_t *pte = walk_pt(virt, false);
    if (!pte || !(*pte & RV_PTE_V)) return (uint64_t)-1;
    return ((*pte >> 10) << 12) | (virt & 0xFFFull);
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
