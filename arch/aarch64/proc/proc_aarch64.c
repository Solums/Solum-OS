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
 * aarch64 per-arch process support.
 *
 * Implements page-table clone/map/free for user address spaces and
 * syscall init. The context switch and user-entry code is in context.as.
 */

#include <stdint.h>
#include <stdbool.h>
#include "proc/proc_arch.h"
#include "kernel/proc/proc.h"
#include "kernel/mm/pmm.h"
#include "boot/li_req.h"
#include "libc/string.h"
#include "mm/vmm_arch.h"
#include "kernel/msg/logk.h"

/* -------- TTBR helpers -------- */

uint64_t arch_task_clone_page_table(void) {
    /* Allocate a new L0 (top-level) page table for user space (TTBR0).
     * We share the kernel half (TTBR1) — on aarch64 kernel and user
     * use separate TTBRs, so we just need an empty user table. */
    uint64_t phys = pmm_alloc();
    if (phys == PMM_INVALID_PAGE) return 0;

    void *virt = phys_to_virt(phys);
    if (!virt) { pmm_free(phys); return 0; }
    memset(virt, 0, PMM_PAGE_SIZE);
    return phys;
}

/* Walk a user page table (rooted at `root`) and return a pointer to
 * the L3 PTE for `va`, allocating intermediate tables as needed. */
static uint64_t *walk_user_pt(uint64_t root, uint64_t va, bool allocate) {
    uint64_t *l0 = (uint64_t *)phys_to_virt(root);
    if (!l0) return NULL;

    uint64_t *l0e = &l0[A64_L0_INDEX(va)];
    if (!(*l0e & A64_DESC_VALID)) {
        if (!allocate) return NULL;
        uint64_t page = pmm_alloc();
        if (page == PMM_INVALID_PAGE) return NULL;
        void *vp = phys_to_virt(page);
        if (!vp) return NULL;
        memset(vp, 0, PMM_PAGE_SIZE);
        *l0e = page | A64_DESC_VALID | A64_DESC_TABLE;
    }
    uint64_t *l1 = (uint64_t *)phys_to_virt(*l0e & A64_PTE_ADDR_MASK);
    if (!l1) return NULL;

    uint64_t *l1e = &l1[A64_L1_INDEX(va)];
    if (!(*l1e & A64_DESC_VALID)) {
        if (!allocate) return NULL;
        uint64_t page = pmm_alloc();
        if (page == PMM_INVALID_PAGE) return NULL;
        void *vp = phys_to_virt(page);
        if (!vp) return NULL;
        memset(vp, 0, PMM_PAGE_SIZE);
        *l1e = page | A64_DESC_VALID | A64_DESC_TABLE;
    }
    uint64_t *l2 = (uint64_t *)phys_to_virt(*l1e & A64_PTE_ADDR_MASK);
    if (!l2) return NULL;

    uint64_t *l2e = &l2[A64_L2_INDEX(va)];
    if (!(*l2e & A64_DESC_VALID)) {
        if (!allocate) return NULL;
        uint64_t page = pmm_alloc();
        if (page == PMM_INVALID_PAGE) return NULL;
        void *vp = phys_to_virt(page);
        if (!vp) return NULL;
        memset(vp, 0, PMM_PAGE_SIZE);
        *l2e = page | A64_DESC_VALID | A64_DESC_TABLE;
    }
    uint64_t *l3 = (uint64_t *)phys_to_virt(*l2e & A64_PTE_ADDR_MASK);
    if (!l3) return NULL;

    return &l3[A64_L3_INDEX(va)];
}

static uint64_t flags_to_a64_user(uint32_t flags) {
    uint64_t pte = A64_DESC_VALID | A64_DESC_PAGE | A64_PTE_AF | A64_PTE_SH_IS;
    if (flags & VMM_MAP_WRITE) pte |= A64_PTE_AP_RW;
    if (flags & VMM_MAP_USER)  pte |= A64_PTE_AP_USER;
    if (!(flags & VMM_MAP_EXEC)) pte |= A64_PTE_UXN | A64_PTE_PXN;
    /* User pages are always Normal WB for now. */
    pte |= ((uint64_t)A64_ATTR_NORMAL << 2);
    return pte;
}

bool arch_task_map_user(uint64_t phys_root, uint64_t vaddr, uint64_t paddr,
                        size_t count, uint32_t flags) {
    uint64_t pte_flags = flags_to_a64_user(flags);
    for (size_t i = 0; i < count; i++) {
        uint64_t va = vaddr + i * PMM_PAGE_SIZE;
        uint64_t pa = paddr + i * PMM_PAGE_SIZE;
        uint64_t *pte = walk_user_pt(phys_root, va, true);
        if (!pte) return false;
        *pte = (pa & A64_PTE_ADDR_MASK) | pte_flags;
    }
    return true;
}

void arch_task_free_address_space(uint64_t root) {
    /* Walk L0 -> L1 -> L2 -> L3, freeing all user pages and page tables. */
    if (root == 0) return;
    uint64_t *l0 = (uint64_t *)phys_to_virt(root);
    if (!l0) return;

    for (int i0 = 0; i0 < 512; i0++) {
        if (!(l0[i0] & A64_DESC_VALID)) continue;
        uint64_t *l1 = (uint64_t *)phys_to_virt(l0[i0] & A64_PTE_ADDR_MASK);
        if (!l1) continue;
        for (int i1 = 0; i1 < 512; i1++) {
            if (!(l1[i1] & A64_DESC_VALID)) continue;
            uint64_t *l2 = (uint64_t *)phys_to_virt(l1[i1] & A64_PTE_ADDR_MASK);
            if (!l2) continue;
            for (int i2 = 0; i2 < 512; i2++) {
                if (!(l2[i2] & A64_DESC_VALID)) continue;
                uint64_t *l3 = (uint64_t *)phys_to_virt(l2[i2] & A64_PTE_ADDR_MASK);
                if (!l3) continue;
                for (int i3 = 0; i3 < 512; i3++) {
                    if (!(l3[i3] & A64_DESC_VALID)) continue;
                    pmm_free(l3[i3] & A64_PTE_ADDR_MASK);
                }
                pmm_free(l2[i2] & A64_PTE_ADDR_MASK);
            }
            pmm_free(l1[i1] & A64_PTE_ADDR_MASK);
        }
        pmm_free(l0[i0] & A64_PTE_ADDR_MASK);
    }
    pmm_free(root);
}

uint64_t arch_task_fork_clone_address_space(uint64_t parent_phys_root) {
    /* Eager copy: allocate a new L0, walk the parent's tables, and
     * for every leaf PTE allocate a fresh physical page and copy. */
    if (parent_phys_root == 0) return 0;

    uint64_t child_root = arch_task_clone_page_table();
    if (child_root == 0) return 0;

    uint64_t *pl0 = (uint64_t *)phys_to_virt(parent_phys_root);
    uint64_t *cl0 = (uint64_t *)phys_to_virt(child_root);
    if (!pl0 || !cl0) return 0;

    for (int i0 = 0; i0 < 512; i0++) {
        if (!(pl0[i0] & A64_DESC_VALID)) continue;
        uint64_t *pl1 = (uint64_t *)phys_to_virt(pl0[i0] & A64_PTE_ADDR_MASK);
        if (!pl1) continue;

        uint64_t cl1_phys = pmm_alloc();
        if (cl1_phys == PMM_INVALID_PAGE) return 0;
        uint64_t *cl1 = (uint64_t *)phys_to_virt(cl1_phys);
        memset(cl1, 0, PMM_PAGE_SIZE);
        cl0[i0] = cl1_phys | A64_DESC_VALID | A64_DESC_TABLE;

        for (int i1 = 0; i1 < 512; i1++) {
            if (!(pl1[i1] & A64_DESC_VALID)) continue;
            uint64_t *pl2 = (uint64_t *)phys_to_virt(pl1[i1] & A64_PTE_ADDR_MASK);
            if (!pl2) continue;

            uint64_t cl2_phys = pmm_alloc();
            if (cl2_phys == PMM_INVALID_PAGE) return 0;
            uint64_t *cl2 = (uint64_t *)phys_to_virt(cl2_phys);
            memset(cl2, 0, PMM_PAGE_SIZE);
            cl1[i1] = cl2_phys | A64_DESC_VALID | A64_DESC_TABLE;

            for (int i2 = 0; i2 < 512; i2++) {
                if (!(pl2[i2] & A64_DESC_VALID)) continue;
                uint64_t *pl3 = (uint64_t *)phys_to_virt(pl2[i2] & A64_PTE_ADDR_MASK);
                if (!pl3) continue;

                uint64_t cl3_phys = pmm_alloc();
                if (cl3_phys == PMM_INVALID_PAGE) return 0;
                uint64_t *cl3 = (uint64_t *)phys_to_virt(cl3_phys);
                memset(cl3, 0, PMM_PAGE_SIZE);
                cl2[i2] = cl3_phys | A64_DESC_VALID | A64_DESC_TABLE;

                for (int i3 = 0; i3 < 512; i3++) {
                    if (!(pl3[i3] & A64_DESC_VALID)) continue;
                    uint64_t src_phys = pl3[i3] & A64_PTE_ADDR_MASK;
                    uint64_t new_phys = pmm_alloc();
                    if (new_phys == PMM_INVALID_PAGE) return 0;
                    void *src = phys_to_virt(src_phys);
                    void *dst = phys_to_virt(new_phys);
                    if (src && dst) memcpy(dst, src, PMM_PAGE_SIZE);
                    cl3[i3] = new_phys | (pl3[i3] & ~A64_PTE_ADDR_MASK);
                }
            }
        }
    }
    return child_root;
}

bool arch_task_setup(struct task *t) {
    (void)t;
    return true;
}

/* -------- syscall init --------
 * On aarch64, syscalls use the SVC instruction which triggers a
 * synchronous exception with EC=0x15 (SVC from AArch64). The VBAR
 * exception table already handles sync exceptions; we just need to
 * make sure the SVC handler is wired up. The existing
 * aarch64_exception_handler() in interrupt_aarch64.c will receive
 * ESR with EC=0x15 and we dispatch from there. */
void arch_syscall_init(void) {
    logk(KERN_INFO "PROC: aarch64 syscall via SVC (EC=0x15)\n");
}
