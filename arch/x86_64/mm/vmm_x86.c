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
 * x86_64 VMM backend.
 *
 * We re-use the page tables Limine set up at boot: the kernel already
 * runs in the higher half (virtual base 0xffffffff80000000) with the
 * first 4 GiB identity-mapped. We keep that mapping and provide
 * vmm_map()/vmm_unmap() that operate on the current PML4 (read via
 * CR3).
 *
 * CRITICAL FIX: Page-table entries contain PHYSICAL addresses. We must
 * convert them to virtual via phys_to_virt() before dereferencing.
 * Previously the code used the physical address directly as a pointer,
 * which worked only because Limine identity-maps the first 4 GiB — but
 * that's not guaranteed and breaks on systems with > 4 GiB RAM.
 */

#include <stdint.h>
#include "mm/vmm_arch.h"
#include "kernel/mm/vmm.h"
#include "kernel/mm/pmm.h"
#include "boot/li_req.h"
#include "libc/string.h"
#include "kernel/msg/printk.h"
#include "kernel/msg/logk.h"

/* Free-VA pool for kernel page allocations. */
#define VMM_KERNEL_POOL_BASE 0xFFFFC00000000000ull
static uint64_t vmm_pool_next = VMM_KERNEL_POOL_BASE;

/* Returns the virtual address of a PTE that maps `va`, allocating
 * intermediate page tables as needed. Returns NULL if allocation
 * fails. */
static x86_pte_t *walk_pt(uint64_t va, bool allocate) {
    uint64_t cr3;
    asm volatile("mov %%cr3, %0" : "=r"(cr3));
    /* CR3 holds the physical base of the PML4; mask off the PCID and
     * flags in the low 12 bits. */
    uint64_t pml4_phys = cr3 & ~0xFFFull;
    x86_pte_t *pml4 = (x86_pte_t *)phys_to_virt(pml4_phys);
    if (!pml4) return NULL;

    x86_pte_t *pml4e = &pml4[X86_PML4_INDEX(va)];
    if (!(*pml4e & X86_PTE_PRESENT)) {
        if (!allocate) return NULL;
        uint64_t page = pmm_alloc();
        if (page == PMM_INVALID_PAGE) return NULL;
        void *vp = phys_to_virt(page);
        if (!vp) return NULL;
        memset(vp, 0, PMM_PAGE_SIZE);
        *pml4e = page | X86_PTE_PRESENT | X86_PTE_WRITE;
    }
    x86_pte_t *pdpt = (x86_pte_t *)phys_to_virt(*pml4e & X86_PTE_ADDR_MASK);
    if (!pdpt) return NULL;

    x86_pte_t *pdpe = &pdpt[X86_PDPT_INDEX(va)];
    if (!(*pdpe & X86_PTE_PRESENT)) {
        if (!allocate) return NULL;
        uint64_t page = pmm_alloc();
        if (page == PMM_INVALID_PAGE) return NULL;
        void *vp = phys_to_virt(page);
        if (!vp) return NULL;
        memset(vp, 0, PMM_PAGE_SIZE);
        *pdpe = page | X86_PTE_PRESENT | X86_PTE_WRITE;
    }
    x86_pte_t *pd = (x86_pte_t *)phys_to_virt(*pdpe & X86_PTE_ADDR_MASK);
    if (!pd) return NULL;

    x86_pte_t *pde = &pd[X86_PD_INDEX(va)];
    if (!(*pde & X86_PTE_PRESENT)) {
        if (!allocate) return NULL;
        uint64_t page = pmm_alloc();
        if (page == PMM_INVALID_PAGE) return NULL;
        void *vp = phys_to_virt(page);
        if (!vp) return NULL;
        memset(vp, 0, PMM_PAGE_SIZE);
        *pde = page | X86_PTE_PRESENT | X86_PTE_WRITE;
    } else if (*pde & X86_PTE_PS) {
        /* 2 MiB huge page — fine for our use, but we can't subdivide
         * it on the fly. Bail. */
        return NULL;
    }
    x86_pte_t *pt = (x86_pte_t *)phys_to_virt(*pde & X86_PTE_ADDR_MASK);
    if (!pt) return NULL;

    return &pt[X86_PT_INDEX(va)];
}

static uint64_t flags_to_x86(uint32_t flags) {
    uint64_t pte = X86_PTE_PRESENT;
    if (flags & VMM_MAP_WRITE) pte |= X86_PTE_WRITE;
    if (flags & VMM_MAP_USER)  pte |= X86_PTE_USER;
    if (flags & VMM_MAP_EXEC)  pte &= ~X86_PTE_NX;
    else                       pte |= X86_PTE_NX;
    if (flags & (VMM_MAP_DEVICE | VMM_MAP_NC)) {
        /* PCD=1, PWT=1 — uncached. */
        pte |= (1u << 3) | (1u << 4);
    }
    return pte;
}

/* Public API — see kernel/mm/vmm.h. */

void vmm_init(void) {
    /* Enable NXE in IA32_EFER so the NX bit in PTEs is honored.
     * MSR 0xC0000080 = IA32_EFER. Bit 11 = NXE. */
    uint32_t lo, hi;
    asm volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(0xC0000080u));
    lo |= (1u << 11);  /* NXE bit is in the low 32 bits */
    asm volatile("wrmsr" : : "a"(lo), "d"(hi), "c"(0xC0000080u));
    logk(KERN_INFO "VMM: x86_64 paging active, NXE enabled, HHDM offset=%lX\n",
           get_hhdm_offset());
}

bool vmm_map(uint64_t virt, uint64_t phys, size_t count, uint32_t flags) {
    uint64_t pte_flags = flags_to_x86(flags);
    for (size_t i = 0; i < count; i++) {
        uint64_t va = virt + i * PMM_PAGE_SIZE;
        uint64_t pa = phys + i * PMM_PAGE_SIZE;
        x86_pte_t *pte = walk_pt(va, true);
        if (!pte) return false;
        *pte = (pa & X86_PTE_ADDR_MASK) | pte_flags;
        asm volatile("invlpg (%0)" : : "r"(va) : "memory");
    }
    return true;
}

bool vmm_unmap(uint64_t virt, size_t count) {
    for (size_t i = 0; i < count; i++) {
        uint64_t va = virt + i * PMM_PAGE_SIZE;
        x86_pte_t *pte = walk_pt(va, false);
        if (!pte) continue;
        *pte = 0;
        asm volatile("invlpg (%0)" : : "r"(va) : "memory");
    }
    return true;
}

uint64_t vmm_translate(uint64_t virt) {
    x86_pte_t *pte = walk_pt(virt, false);
    if (!pte || !(*pte & X86_PTE_PRESENT)) return (uint64_t)-1;
    return (*pte & X86_PTE_ADDR_MASK) | (virt & 0xFFFull);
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
