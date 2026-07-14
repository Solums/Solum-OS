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
 * x86_64 per-arch process support.
 *
 * CRITICAL FIX: All page-table operations use phys_to_virt() to convert
 * physical addresses in PTEs to virtual pointers before dereferencing.
 * Previously the code assumed physical addresses could be used directly
 * as virtual pointers (relying on Limine's identity mapping of the
 * first 4 GiB), which is fragile and breaks on > 4 GiB systems.
 */

#include <stdint.h>
#include <stdbool.h>
#include "libc/string.h"
#include "proc/proc_arch.h"
#include "kernel/proc/proc.h"
#include "kernel/mm/pmm.h"
#include "boot/li_req.h"
#include "interrupt/idt.h"
#include "mm/vmm_arch.h"
#include "kernel/msg/printk.h"
#include "kernel/msg/logk.h"

/* The TSS is defined in idt.c. We access it to update RSP0. */
extern struct tss_entry tss;

/* Defined in the asm file. */
extern void syscall_entry(void);

/* -------- TSS update -------- */

void arch_set_kernel_stack(void *stack_top) {
    /* TSS RSP0 is split into low/high 32-bit fields. */
    uint64_t v = (uint64_t)stack_top;
    tss.rsp0_low  = (uint32_t)(v & 0xFFFFFFFF);
    tss.rsp0_high = (uint32_t)(v >> 32);
}

/* -------- page table clone -------- */

uint64_t arch_task_clone_page_table(void) {
    uint64_t phys = pmm_alloc();
    if (phys == PMM_INVALID_PAGE) return 0;

    /* Get the virtual pointer to the new PML4. */
    uint64_t *new_pml4 = (uint64_t *)phys_to_virt(phys);
    if (!new_pml4) {
        pmm_free(phys);
        return 0;
    }
    memset(new_pml4, 0, PMM_PAGE_SIZE);

    /* Read the current CR3 to find the kernel PML4. */
    uint64_t cr3;
    asm volatile("mov %%cr3, %0" : "=r"(cr3));
    uint64_t *kern_pml4 = (uint64_t *)phys_to_virt(cr3 & ~0xFFFull);
    if (!kern_pml4) {
        pmm_free(phys);
        return 0;
    }

    /* Copy only kernel-space entries (256-511). User entries (0-255)
     * stay zero. */
    for (int i = 256; i < 512; i++) {
        new_pml4[i] = kern_pml4[i];
    }

    return phys;
}

/* -------- user mapping -------- */

/* Walk the page table rooted at `phys_root` and map `vaddr` -> `paddr`.
 * Allocates intermediate tables as needed via PMM. All PTE addresses
 * are converted via phys_to_virt() before dereferencing.
 *
 * CRITICAL: Intermediate page-table entries (PML4E, PDPE, PDE) MUST
 * have the User bit (0x004) set if the final PTE has it. x86_64
 * propagates permission checks through the entire hierarchy — if any
 * level lacks the User bit, user-mode access is denied even if the
 * leaf PTE has it. */
bool arch_task_map_user(uint64_t phys_root, uint64_t vaddr, uint64_t paddr,
                        size_t count, uint32_t flags) {
    uint64_t *pml4 = (uint64_t *)phys_to_virt(phys_root);
    if (!pml4) return false;

    /* Translate VMM flags to x86 PTE flags. */
    uint64_t pte_flags = 0x001;  /* Present */
    if (flags & 1) pte_flags |= 0x002;  /* Write */
    if (flags & 8) pte_flags |= 0x004;  /* User */
    if (!(flags & 4)) pte_flags |= (1ull << 63);  /* NX if not executable */

    /* Intermediate-table flags: Present + Write. Add User if the
     * mapping is for user space, so the hierarchy allows user access. */
    uint64_t mid_flags = 0x003;  /* Present + Write */
    if (flags & 8) mid_flags |= 0x004;  /* User */

    for (size_t i = 0; i < count; i++) {
        uint64_t va = vaddr + i * PMM_PAGE_SIZE;
        uint64_t pa = paddr + i * PMM_PAGE_SIZE;

        uint64_t *pml4e = &pml4[(va >> 39) & 0x1FF];
        uint64_t *pdpt;
        if (!(*pml4e & 0x001)) {
            uint64_t t = pmm_alloc();
            if (t == PMM_INVALID_PAGE) return false;
            void *vp = phys_to_virt(t);
            if (!vp) return false;
            memset(vp, 0, PMM_PAGE_SIZE);
            *pml4e = t | mid_flags;
        }
        /* If the entry exists but lacks User bit, OR it in. */
        if ((flags & 8) && !(*pml4e & 0x004)) *pml4e |= 0x004;
        pdpt = (uint64_t *)phys_to_virt(*pml4e & ~0xFFFull);
        if (!pdpt) return false;

        uint64_t *pdpe = &pdpt[(va >> 30) & 0x1FF];
        uint64_t *pd;
        if (!(*pdpe & 0x001)) {
            uint64_t t = pmm_alloc();
            if (t == PMM_INVALID_PAGE) return false;
            void *vp = phys_to_virt(t);
            if (!vp) return false;
            memset(vp, 0, PMM_PAGE_SIZE);
            *pdpe = t | mid_flags;
        }
        if ((flags & 8) && !(*pdpe & 0x004)) *pdpe |= 0x004;
        pd = (uint64_t *)phys_to_virt(*pdpe & ~0xFFFull);
        if (!pd) return false;

        uint64_t *pde = &pd[(va >> 21) & 0x1FF];
        uint64_t *pt;
        if (!(*pde & 0x001)) {
            uint64_t t = pmm_alloc();
            if (t == PMM_INVALID_PAGE) return false;
            void *vp = phys_to_virt(t);
            if (!vp) return false;
            memset(vp, 0, PMM_PAGE_SIZE);
            *pde = t | mid_flags;
        }
        if ((flags & 8) && !(*pde & 0x004)) *pde |= 0x004;
        pt = (uint64_t *)phys_to_virt(*pde & ~0xFFFull);
        if (!pt) return false;

        uint64_t *pte = &pt[(va >> 12) & 0x1FF];
        *pte = (pa & ~0xFFFull) | pte_flags;
    }

    return true;
}

/* -------- syscall MSR setup -------- */

#define MSR_EFER    0xC0000080
#define MSR_STAR    0xC0000081
#define MSR_LSTAR   0xC0000082
#define MSR_CSTAR   0xC0000083
#define MSR_FMASK   0xC0000084

#define EFER_SCE    (1u << 0)

static inline void wrmsr(uint32_t msr, uint64_t val) {
    uint32_t lo = (uint32_t)(val & 0xFFFFFFFF);
    uint32_t hi = (uint32_t)(val >> 32);
    asm volatile("wrmsr" : : "a"(lo), "d"(hi), "c"(msr));
}

static inline uint64_t rdmsr(uint32_t msr) {
    uint32_t lo, hi;
    asm volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    return ((uint64_t)hi << 32) | lo;
}

void arch_syscall_init(void) {
    /* Enable SYSCALL in EFER. */
    uint64_t efer = rdmsr(MSR_EFER);
    efer |= EFER_SCE;
    wrmsr(MSR_EFER, efer);

    /* STAR: kernel CS in [47:32], user base in [63:48].
     * For SYSCALL: CS = 0x08, SS = 0x10.
     * For SYSRET: we use IRETQ, so [63:48] is informational only. */
    uint64_t star = ((uint64_t)0x08 << 32) | ((uint64_t)0x08 << 48);
    wrmsr(MSR_STAR, star);

    /* LSTAR: RIP for SYSCALL. */
    wrmsr(MSR_LSTAR, (uint64_t)syscall_entry);

    /* FMASK: clear IF (bit 9) on SYSCALL entry. */
    wrmsr(MSR_FMASK, (1u << 9));

    logk(KERN_INFO "PROC: x86_64 syscall entry installed (SYSCALL/SYSRET MSRs)\n");
}

/* -------- arch_task_setup -------- */

bool arch_task_setup(struct task *t) {
    (void)t;
    return true;
}

/* -------- fork: clone the user address space --------
 *
 * Walk the parent's PML4 user entries (0..255), and for every present
 * leaf 4 KiB PTE allocate a fresh physical page, copy the parent's
 * page contents into it, and install the new PTE in the child's PML4
 * with the same flags. Intermediate table levels are allocated on
 * demand. Kernel-space entries (256..511) are copied verbatim from
 * the parent so the child shares the kernel half.
 *
 * This is the "eager copy" variant of fork -- no copy-on-write. It's
 * simpler and correct; the cost is a page-per-page copy at fork()
 * time, which is fine for a small OS.
 *
 * Returns the physical address of the child's new PML4, or 0 on
 * failure (in which case all allocated pages are leaked -- acceptable
 * for an OS that doesn't yet reclaim memory aggressively).
 */
uint64_t arch_task_fork_clone_address_space(uint64_t parent_phys_root) {
    /* Validate the parent root. phys_to_virt(0) returns the HHDM base
     * (not NULL), so we must check explicitly. */
    if (parent_phys_root == 0 || parent_phys_root == PMM_INVALID_PAGE) {
        return 0;
    }

    /* Allocate the child's PML4. */
    uint64_t child_pml4_phys = pmm_alloc();
    if (child_pml4_phys == PMM_INVALID_PAGE) return 0;
    uint64_t *child_pml4 = (uint64_t *)phys_to_virt(child_pml4_phys);
    if (!child_pml4) { pmm_free(child_pml4_phys); return 0; }
    memset(child_pml4, 0, PMM_PAGE_SIZE);

    uint64_t *parent_pml4 = (uint64_t *)phys_to_virt(parent_phys_root);
    if (!parent_pml4) { pmm_free(child_pml4_phys); return 0; }

    /* Copy kernel-space entries (256..511) verbatim. */
    for (int i = 256; i < 512; i++) {
        child_pml4[i] = parent_pml4[i];
    }

    /* Walk user PML4 entries (0..255). */
    for (int pml4i = 0; pml4i < 256; pml4i++) {
        uint64_t pml4e = parent_pml4[pml4i];
        if (!(pml4e & X86_PTE_PRESENT)) continue;

        uint64_t *parent_pdpt = (uint64_t *)phys_to_virt(pml4e & X86_PTE_ADDR_MASK);
        if (!parent_pdpt) continue;

        /* Allocate child PDPT. */
        uint64_t child_pdpt_phys = pmm_alloc();
        if (child_pdpt_phys == PMM_INVALID_PAGE) return 0;
        uint64_t *child_pdpt = (uint64_t *)phys_to_virt(child_pdpt_phys);
        if (!child_pdpt) return 0;
        memset(child_pdpt, 0, PMM_PAGE_SIZE);
        /* Preserve all non-address flags (bits 0-11 + NX bit 63). */
        child_pml4[pml4i] = child_pdpt_phys | (pml4e & ~X86_PTE_ADDR_MASK);

        for (int pdpti = 0; pdpti < 512; pdpti++) {
            uint64_t pdpe = parent_pdpt[pdpti];
            if (!(pdpe & X86_PTE_PRESENT)) continue;

            uint64_t *parent_pd = (uint64_t *)phys_to_virt(pdpe & X86_PTE_ADDR_MASK);
            if (!parent_pd) continue;

            /* Allocate child PD. */
            uint64_t child_pd_phys = pmm_alloc();
            if (child_pd_phys == PMM_INVALID_PAGE) return 0;
            uint64_t *child_pd = (uint64_t *)phys_to_virt(child_pd_phys);
            if (!child_pd) return 0;
            memset(child_pd, 0, PMM_PAGE_SIZE);
            child_pdpt[pdpti] = child_pd_phys | (pdpe & ~X86_PTE_ADDR_MASK);

            for (int pdi = 0; pdi < 512; pdi++) {
                uint64_t pde = parent_pd[pdi];
                if (!(pde & X86_PTE_PRESENT)) continue;

                /* 2 MiB pages: we cannot COW them safely (the parent
                 * would see the child's writes). Refuse to fork. */
                if (pde & X86_PTE_PS) {
                    return 0;
                }

                uint64_t *parent_pt = (uint64_t *)phys_to_virt(pde & X86_PTE_ADDR_MASK);
                if (!parent_pt) continue;

                /* Allocate child PT. */
                uint64_t child_pt_phys = pmm_alloc();
                if (child_pt_phys == PMM_INVALID_PAGE) return 0;
                uint64_t *child_pt = (uint64_t *)phys_to_virt(child_pt_phys);
                if (!child_pt) return 0;
                memset(child_pt, 0, PMM_PAGE_SIZE);
                child_pd[pdi] = child_pt_phys | (pde & ~X86_PTE_ADDR_MASK);

                for (int pti = 0; pti < 512; pti++) {
                    uint64_t pte = parent_pt[pti];
                    if (!(pte & X86_PTE_PRESENT)) continue;

                    /* Allocate a new physical page for the child. */
                    uint64_t new_phys = pmm_alloc();
                    if (new_phys == PMM_INVALID_PAGE) return 0;

                    /* Copy the parent's page contents. */
                    void *src = phys_to_virt(pte & X86_PTE_ADDR_MASK);
                    void *dst = phys_to_virt(new_phys);
                    if (!src || !dst) return 0;
                    memcpy(dst, src, PMM_PAGE_SIZE);

                    /* Preserve all non-address flags including NX (bit 63). */
                    child_pt[pti] = new_phys | (pte & ~X86_PTE_ADDR_MASK);
                }
            }
        }
    }

    return child_pml4_phys;
}

/* -------- arch_task_free_address_space --------
 *
 * Walk the user portion of a PML4 (entries 0..255) and free every
 * page-table page (PDPT, PD, PT) and every leaf user physical page.
 * Kernel-space entries (256..511) are shared and NOT freed.
 *
 * Called from task_exit / task_wait to release the address space of
 * a dying process. This is the inverse of arch_task_fork_clone_address_space
 * and also handles the page tables created by arch_task_map_user / the
 * ELF loader.
 */
void arch_task_free_address_space(uint64_t pml4_phys) {
    if (pml4_phys == 0 || pml4_phys == PMM_INVALID_PAGE) return;
    uint64_t *pml4 = (uint64_t *)phys_to_virt(pml4_phys);
    if (!pml4) return;

    for (int pml4i = 0; pml4i < 256; pml4i++) {
        uint64_t pml4e = pml4[pml4i];
        if (!(pml4e & X86_PTE_PRESENT)) continue;

        uint64_t *pdpt = (uint64_t *)phys_to_virt(pml4e & X86_PTE_ADDR_MASK);
        if (!pdpt) continue;

        for (int pdpti = 0; pdpti < 512; pdpti++) {
            uint64_t pdpe = pdpt[pdpti];
            if (!(pdpe & X86_PTE_PRESENT)) continue;

            /* 1 GiB huge page (PDPTE.PS=1) — free the single page. */
            if (pdpe & X86_PTE_PS) {
                pmm_free(pdpe & X86_PTE_ADDR_MASK);
                continue;
            }

            uint64_t *pd = (uint64_t *)phys_to_virt(pdpe & X86_PTE_ADDR_MASK);
            if (!pd) continue;

            for (int pdi = 0; pdi < 512; pdi++) {
                uint64_t pde = pd[pdi];
                if (!(pde & X86_PTE_PRESENT)) continue;

                /* 2 MiB huge page (PDE.PS=1) — free the single page. */
                if (pde & X86_PTE_PS) {
                    pmm_free(pde & X86_PTE_ADDR_MASK);
                    continue;
                }

                uint64_t *pt = (uint64_t *)phys_to_virt(pde & X86_PTE_ADDR_MASK);
                if (!pt) continue;

                for (int pti = 0; pti < 512; pti++) {
                    uint64_t pte = pt[pti];
                    if (!(pte & X86_PTE_PRESENT)) continue;
                    /* Free the leaf user physical page. */
                    pmm_free(pte & X86_PTE_ADDR_MASK);
                }
                /* Free the PT itself. */
                pmm_free(pde & X86_PTE_ADDR_MASK);
            }
            /* Free the PD itself. */
            pmm_free(pdpe & X86_PTE_ADDR_MASK);
        }
        /* Free the PDPT itself. */
        pmm_free(pml4e & X86_PTE_ADDR_MASK);
    }
    /* Free the PML4 itself. */
    pmm_free(pml4_phys);
}
