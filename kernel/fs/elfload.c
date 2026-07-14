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
 * ELF64 binary loader — Linux 1.0 binfmt_elf style.
 *
 * Supports static ET_EXEC, dynamic ET_EXEC with PT_INTERP, and PIE
 * (ET_DYN). The loader does NOT process relocations — that is the
 * interpreter's job (ld.so). All program-header accesses are bounds-
 * checked; PT_LOAD segments outside the user VA window are refused.
 */

#include <stdint.h>
#include <stdbool.h>
#include "kernel/fs/elfload.h"
#include "kernel/mm/pmm.h"
#include "kernel/mm/vmm.h"
#include "boot/li_req.h"
#include "proc/proc_arch.h"
#include "kernel/msg/printk.h"
#include "kernel/msg/logk.h"
#include "libc/string.h"

/* -------- ELF identification constants (linux/elf.h) -------- */

#define EI_MAG0       0
#define EI_MAG1       1
#define EI_MAG2       2
#define EI_MAG3       3
#define EI_CLASS      4
#define EI_DATA       5
#define EI_VERSION    6

#define ELFMAG0    0x7F
#define ELFMAG1    'E'
#define ELFMAG2    'L'
#define ELFMAG3    'F'

#define ELFCLASS64    2
#define ELFDATA2LSB   1

#define ET_NONE    0
#define ET_REL     1
#define ET_EXEC    2
#define ET_DYN     3   /* PIE executable or shared library */
#define ET_CORE    4

#define PT_NULL     0
#define PT_LOAD     1
#define PT_DYNAMIC  2
#define PT_INTERP   3   /* Path to dynamic linker */
#define PT_NOTE     4
#define PT_SHLIB    5
#define PT_PHDR     6

#define PF_X  1
#define PF_W  2
#define PF_R  4

#if defined(__x86_64__)
#define EM_CURRENT  62    /* EM_X86_64 */
#elif defined(__aarch64__)
#define EM_CURRENT  183   /* EM_AARCH64 */
#elif defined(__riscv) && __riscv_xlen == 64
#define EM_CURRENT  243   /* EM_RISCV */
#else
#define EM_CURRENT  0
#endif

/* Highest user virtual address we will map. Anything that would land
 * at or above this is refused to keep PT_LOAD segments from colliding
 * with the kernel higher-half mapping. On x86_64 the canonical user
 * window is [0, 2^47); on aarch64/riscv64 we use the same cap. */
#define USER_ADDR_LIMIT  0x800000000000ull

/* -------- ELF64 on-disk structures -------- */

typedef uint16_t Elf64_Half;
typedef uint32_t Elf64_Word;
typedef uint64_t Elf64_Addr;
typedef uint64_t Elf64_Off;
typedef uint64_t Elf64_Xword;

typedef struct {
    unsigned char e_ident[16];
    Elf64_Half    e_type;
    Elf64_Half    e_machine;
    Elf64_Word    e_version;
    Elf64_Addr    e_entry;
    Elf64_Off     e_phoff;
    Elf64_Off     e_shoff;
    Elf64_Word    e_flags;
    Elf64_Half    e_ehsize;
    Elf64_Half    e_phentsize;
    Elf64_Half    e_phnum;
    Elf64_Half    e_shentsize;
    Elf64_Half    e_shnum;
    Elf64_Half    e_shstrndx;
} Elf64_Ehdr;

typedef struct {
    Elf64_Word    p_type;
    Elf64_Word    p_flags;
    Elf64_Off     p_offset;
    Elf64_Addr    p_vaddr;
    Elf64_Addr    p_paddr;
    Elf64_Xword   p_filesz;
    Elf64_Xword   p_memsz;
    Elf64_Xword   p_align;
} Elf64_Phdr;

/* -------- helpers -------- */

static bool elf_bounds_ok(uint64_t base, uint64_t sz, uint64_t image_size) {
    if (base > image_size) return false;
    if (sz > image_size - base) return false;
    return true;
}

static uint32_t phdr_flags_to_vmm(Elf64_Word p_flags) {
    uint32_t f = VMM_MAP_USER;
    if (p_flags & PF_R) f |= VMM_MAP_READ;
    if (p_flags & PF_W) f |= VMM_MAP_WRITE;
    if (p_flags & PF_X) f |= VMM_MAP_EXEC;
    return f;
}

/* Common core that loads PT_LOAD segments of an ELF image into the
 * given address space. `forced_load_base` is added to every p_vaddr;
 * pass 0 for ET_EXEC, or the computed load_base for ET_DYN.
 *
 * On entry: `eh` and `phdr` are already validated by the caller.
 * On success: fills `info` with entry/brk_base/phdr_vaddr/etc.
 * On failure: returns false (caller cleans up the address space). */
static bool elf_load_core(const Elf64_Ehdr *eh,
                          const Elf64_Phdr *phdr,
                          const void *image, size_t size,
                          uint64_t page_table_root,
                          uint64_t forced_load_base,
                          struct elf_load_info *info) {
    uint64_t highest_vaddr = 0;
    bool loaded_any = false;
    bool interp_seen = false;

    /* First pass: extract PT_INTERP path and validate PT_LOAD ranges. */
    for (int i = 0; i < eh->e_phnum; i++) {
        if (phdr[i].p_type == PT_INTERP) {
            if (interp_seen) {
                logk(KERN_ERR "ELF: multiple PT_INTERP segments\n");
                return false;
            }
            interp_seen = true;
            if (phdr[i].p_filesz == 0 ||
                phdr[i].p_filesz > INTERP_PATH_MAX) {
                logk(KERN_ERR "ELF: PT_INTERP path size %llu out of range\n",
                     (unsigned long long)phdr[i].p_filesz);
                return false;
            }
            if (!elf_bounds_ok(phdr[i].p_offset, phdr[i].p_filesz, size)) {
                logk(KERN_ERR "ELF: PT_INTERP file data out of bounds\n");
                return false;
            }
            const char *p = (const char *)image + phdr[i].p_offset;
            size_t pl = (size_t)phdr[i].p_filesz;
            /* PT_INTERP filesz includes the trailing NUL. */
            if (pl > 0 && p[pl - 1] != '\0') {
                logk(KERN_ERR "ELF: PT_INTERP not NUL-terminated\n");
                return false;
            }
            memcpy(info->interp_path, p, pl);
            /* Ensure NUL even if filesz was 0. */
            if (pl == 0) info->interp_path[0] = '\0';
            else if (pl < INTERP_PATH_MAX) info->interp_path[pl] = '\0';
            info->interp_path[INTERP_PATH_MAX - 1] = '\0';
        }
    }

    /* Second pass: load PT_LOAD segments. */
    for (int i = 0; i < eh->e_phnum; i++) {
        if (phdr[i].p_type != PT_LOAD) continue;

        Elf64_Xword filesz = phdr[i].p_filesz;
        Elf64_Xword memsz  = phdr[i].p_memsz;
        Elf64_Addr  vaddr  = phdr[i].p_vaddr + forced_load_base;
        Elf64_Off   offset = phdr[i].p_offset;

        if (memsz < filesz) {
            logk(KERN_ERR "ELF: segment %d memsz (%llu) < filesz (%llu)\n",
                 i, (unsigned long long)memsz, (unsigned long long)filesz);
            return false;
        }

        if (!elf_bounds_ok(offset, filesz, size)) {
            logk(KERN_ERR "ELF: segment %d file data out of bounds\n", i);
            return false;
        }

        if (vaddr >= USER_ADDR_LIMIT) {
            logk(KERN_ERR "ELF: segment %d vaddr %p exceeds user limit\n",
                 i, (void *)vaddr);
            return false;
        }
        if (memsz > USER_ADDR_LIMIT - vaddr) {
            logk(KERN_ERR "ELF: segment %d vaddr+memsz overflows user VA\n", i);
            return false;
        }

        uint64_t start_page = vaddr & ~((uint64_t)PMM_PAGE_SIZE - 1);
        uint64_t end_addr   = vaddr + memsz;
        uint64_t end_page   = (end_addr + PMM_PAGE_SIZE - 1) &
                              ~((uint64_t)PMM_PAGE_SIZE - 1);
        size_t num_pages    = (end_page - start_page) / PMM_PAGE_SIZE;
        if (num_pages == 0) continue;

        uint64_t phys = pmm_alloc_range(num_pages);
        if (phys == PMM_INVALID_PAGE) {
            logk(KERN_ERR "ELF: out of memory for segment %d (%u pages)\n",
                 i, (unsigned)num_pages);
            return false;
        }

        void *virt_base = phys_to_virt(phys);
        if (!virt_base) {
            logk(KERN_ERR "ELF: phys_to_virt failed for segment %d\n", i);
            return false;
        }

        /* Zero the whole backing store (BSS + tail). */
        memset(virt_base, 0, num_pages * PMM_PAGE_SIZE);

        if (filesz > 0) {
            const uint8_t *src = (const uint8_t *)image + offset;
            uint8_t *dst = (uint8_t *)virt_base + (vaddr - start_page);
            memcpy(dst, src, filesz);
        }

        uint32_t map_flags = phdr_flags_to_vmm(phdr[i].p_flags);
        if (!arch_task_map_user(page_table_root, start_page, phys,
                                 num_pages, map_flags)) {
            logk(KERN_ERR "ELF: failed to map segment %d [%p..%p)\n",
                 i, (void *)start_page, (void *)end_page);
            return false;
        }

        for (size_t p = 0; p < num_pages; p++) {
            uint64_t va = start_page + p * PMM_PAGE_SIZE;
#if defined(__x86_64__)
            asm volatile("invlpg (%0)" : : "r"(va) : "memory");
#elif defined(__aarch64__)
            asm volatile("tlbi vae1, %0" : : "r"(va >> 12) : "memory");
#elif defined(__riscv) && __riscv_xlen == 64
            asm volatile("sfence.vma %0, zero" : : "r"(va) : "memory");
#endif
        }

        if (end_addr > highest_vaddr) highest_vaddr = end_addr;
        loaded_any = true;
    }

    if (!loaded_any) {
        logk(KERN_ERR "ELF: no PT_LOAD segments found\n");
        return false;
    }

    /* Fill in info. */
    info->entry     = eh->e_entry + forced_load_base;
    info->brk_base  = (highest_vaddr + PMM_PAGE_SIZE - 1) &
                      ~((uint64_t)PMM_PAGE_SIZE - 1);
    info->phnum     = eh->e_phnum;
    info->phent     = eh->e_phentsize;
    info->load_base = forced_load_base;
    info->loaded    = true;

    /* Find PT_PHDR (preferred) or derive phdr_vaddr from e_phoff +
     * load_base (Linux 1.0 uses the latter). We use the latter for
     * simplicity — it works because PT_LOAD segment 0 typically starts
     * at vaddr 0 and contains the ELF header + phdr table. */
    info->phdr_vaddr = eh->e_phoff + forced_load_base;
    for (int i = 0; i < eh->e_phnum; i++) {
        if (phdr[i].p_type == PT_PHDR) {
            info->phdr_vaddr = phdr[i].p_vaddr + forced_load_base;
            break;
        }
    }

    if (eh->e_entry == 0) {
        logk(KERN_ERR "ELF: e_entry is 0 — no entry point\n");
        return false;
    }
    if (info->entry >= USER_ADDR_LIMIT) {
        logk(KERN_ERR "ELF: entry %p exceeds user limit\n", (void *)info->entry);
        return false;
    }

    return true;
}

/* Validate the ELF header (magic, class, endianness, machine, phdrs). */
static bool elf_validate_header(const Elf64_Ehdr *eh, size_t size) {
    if (size < sizeof(Elf64_Ehdr)) {
        logk(KERN_ERR "ELF: image too small (%zu bytes)\n", size);
        return false;
    }
    if (eh->e_ident[EI_MAG0] != ELFMAG0 ||
        eh->e_ident[EI_MAG1] != ELFMAG1 ||
        eh->e_ident[EI_MAG2] != ELFMAG2 ||
        eh->e_ident[EI_MAG3] != ELFMAG3) {
        logk(KERN_ERR "ELF: bad magic (not \\x7FELF)\n");
        return false;
    }
    if (eh->e_ident[EI_CLASS] != ELFCLASS64) {
        logk(KERN_ERR "ELF: not ELF64 (class=%u)\n", eh->e_ident[EI_CLASS]);
        return false;
    }
    if (eh->e_ident[EI_DATA] != ELFDATA2LSB) {
        logk(KERN_ERR "ELF: not little-endian (data=%u)\n", eh->e_ident[EI_DATA]);
        return false;
    }
    if (eh->e_type != ET_EXEC && eh->e_type != ET_DYN) {
        logk(KERN_ERR "ELF: refusing e_type=%u (only ET_EXEC/ET_DYN supported)\n",
             eh->e_type);
        return false;
    }
    if (eh->e_machine != EM_CURRENT) {
        logk(KERN_ERR "ELF: wrong machine (got %u, want %d)\n",
             eh->e_machine, EM_CURRENT);
        return false;
    }
    if (eh->e_phoff == 0 || eh->e_phnum == 0) {
        logk(KERN_ERR "ELF: no program headers\n");
        return false;
    }
    if (eh->e_phentsize < sizeof(Elf64_Phdr)) {
        logk(KERN_ERR "ELF: p_phentsize=%u too small (need %zu)\n",
             eh->e_phentsize, sizeof(Elf64_Phdr));
        return false;
    }
    if (!elf_bounds_ok(eh->e_phoff,
                       (uint64_t)eh->e_phnum * eh->e_phentsize,
                       size)) {
        logk(KERN_ERR "ELF: program headers out of bounds (phoff=%llu phnum=%u)\n",
             (unsigned long long)eh->e_phoff, eh->e_phnum);
        return false;
    }
    return true;
}

/* Compute the load_base for an ET_DYN image. We follow Linux 1.0's
 * approach: for the main program, pick the next free address at or
 * above 0x400000 so the PIE lands in a deterministic spot. For the
 * interpreter, the caller passes a fixed base. */
static uint64_t compute_dyn_load_base(const Elf64_Ehdr *eh,
                                       const Elf64_Phdr *phdr,
                                       uint64_t forced_base,
                                       bool force_fixed) {
    if (eh->e_type != ET_DYN) return 0;
    if (force_fixed) return forced_base;

    /* Find the minimum p_vaddr among PT_LOAD segments. */
    uint64_t min_vaddr = (uint64_t)-1;
    for (int i = 0; i < eh->e_phnum; i++) {
        if (phdr[i].p_type == PT_LOAD && phdr[i].p_vaddr < min_vaddr) {
            min_vaddr = phdr[i].p_vaddr;
        }
    }
    if (min_vaddr == (uint64_t)-1) return 0;

    /* For PIE executables, anchor at 0x400000 (matching Linux 1.0's
     * ELF_START_MMAP convention of placing user executables low in
     * the address space). The actual p_vaddrs in tcc/gcc PIE output
     * start at 0, so load_base = 0x400000 - 0 = 0x400000. */
    uint64_t base = 0x400000;
    if (min_vaddr > base) base = min_vaddr;  /* already above */
    return base - min_vaddr;
}

/* -------- public API -------- */

bool elf_load_program(const void *image, size_t size,
                      uint64_t page_table_root,
                      struct elf_load_info *info) {
    if (!image || !info || size < sizeof(Elf64_Ehdr)) return false;

    memset(info, 0, sizeof(*info));
    info->phent = sizeof(Elf64_Phdr);  /* sensible default */

    const Elf64_Ehdr *eh = (const Elf64_Ehdr *)image;
    if (!elf_validate_header(eh, size)) return false;

    const Elf64_Phdr *phdr = (const Elf64_Phdr *)((const uint8_t *)image + eh->e_phoff);

    uint64_t load_base = compute_dyn_load_base(eh, phdr, 0, false);

    if (!elf_load_core(eh, phdr, image, size, page_table_root,
                        load_base, info)) {
        return false;
    }

    logk(KERN_INFO "ELF: program entry=%p brk=%p interp='%s'\n",
         (void *)info->entry, (void *)info->brk_base,
         info->interp_path[0] ? info->interp_path : "(none)");

    return true;
}

bool elf_load_interp(const void *image, size_t size,
                     uint64_t page_table_root,
                     uint64_t load_base,
                     struct elf_load_info *info) {
    if (!image || !info || size < sizeof(Elf64_Ehdr)) return false;

    memset(info, 0, sizeof(*info));
    info->phent = sizeof(Elf64_Phdr);

    const Elf64_Ehdr *eh = (const Elf64_Ehdr *)image;
    if (!elf_validate_header(eh, size)) return false;

    const Elf64_Phdr *phdr = (const Elf64_Phdr *)((const uint8_t *)image + eh->e_phoff);

    /* The interpreter is forced to load at `load_base`. For ET_DYN,
     * compute the offset so that the lowest p_vaddr lands at load_base.
     * For ET_EXEC, ignore load_base (the interpreter is position-fixed
     * by its own p_vaddrs). */
    uint64_t actual_load_base;
    if (eh->e_type == ET_DYN) {
        uint64_t min_vaddr = (uint64_t)-1;
        for (int i = 0; i < eh->e_phnum; i++) {
            if (phdr[i].p_type == PT_LOAD && phdr[i].p_vaddr < min_vaddr) {
                min_vaddr = phdr[i].p_vaddr;
            }
        }
        if (min_vaddr == (uint64_t)-1) return false;
        actual_load_base = load_base - min_vaddr;
    } else {
        actual_load_base = 0;
    }

    if (!elf_load_core(eh, phdr, image, size, page_table_root,
                        actual_load_base, info)) {
        return false;
    }

    logk(KERN_INFO "ELF: interpreter entry=%p base=%p\n",
         (void *)info->entry, (void *)info->load_base);

    return true;
}

/* -------- Legacy wrappers -------- */

uint64_t elf_load_with_brk(const void *image, size_t size,
                           uint64_t page_table_root,
                           uint64_t *brk_base_out) {
    struct elf_load_info info;
    if (!elf_load_program(image, size, page_table_root, &info)) return 0;
    if (brk_base_out) *brk_base_out = info.brk_base;
    /* Legacy callers expect 0 on failure; for static binaries without
     * PT_INTERP, the program entry is what they want. If the binary
     * unexpectedly has PT_INTERP, return 0 to signal "needs interp"
     * (the caller must use the new API). */
    if (info.interp_path[0]) {
        logk(KERN_ERR "ELF: legacy elf_load_with_brk called on a binary "
                      "with PT_INTERP='%s' — caller must use elf_load_program\n",
             info.interp_path);
        return 0;
    }
    return info.entry;
}

uint64_t elf_load(const void *image, size_t size, uint64_t page_table_root) {
    return elf_load_with_brk(image, size, page_table_root, NULL);
}
