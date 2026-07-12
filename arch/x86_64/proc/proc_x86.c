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
