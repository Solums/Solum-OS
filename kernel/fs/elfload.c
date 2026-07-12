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
 * ELF64 static binary loader.
 *
 * Only supports:
 *   - ELF64
 *   - Little-endian
 *   - x86_64 / aarch64 / riscv64 (EM_X86_64 / EM_AARCH64 / EM_RISCV)
 *   - Statically linked (ET_EXEC)
 *   - PT_LOAD segments with filesz <= memsz
 *
 * For each PT_LOAD segment we:
 *   1. Allocate physical pages via PMM.
 *   2. Map them into the user address space at vaddr.
 *   3. Copy the file contents (filesz bytes).
 *   4. Zero-fill the BSS portion (memsz - filesz bytes).
 *
 * The entry point is e_entry from the ELF header.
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

/* ELF identification. */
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

#define ET_EXEC    2
#define PT_LOAD    1

#if defined(__x86_64__)
#define EM_CURRENT  62    /* EM_X86_64 */
#elif defined(__aarch64__)
#define EM_CURRENT  183   /* EM_AARCH64 */
#elif defined(__riscv) && __riscv_xlen == 64
#define EM_CURRENT  243   /* EM_RISCV */
#else
#define EM_CURRENT  0
#endif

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

#define PF_X  1
#define PF_W  2
#define PF_R  4

uint64_t elf_load(const void *image, size_t size, uint64_t page_table_root) {
    if (!image || size < sizeof(Elf64_Ehdr)) return 0;

    const Elf64_Ehdr *eh = (const Elf64_Ehdr *)image;

    /* Validate magic. */
    if (eh->e_ident[EI_MAG0] != ELFMAG0 ||
        eh->e_ident[EI_MAG1] != ELFMAG1 ||
        eh->e_ident[EI_MAG2] != ELFMAG2 ||
        eh->e_ident[EI_MAG3] != ELFMAG3) {
        logk(KERN_ERR "ELF: bad magic\n");
        return 0;
    }

    /* Validate class + endianness. */
    if (eh->e_ident[EI_CLASS] != ELFCLASS64 ||
        eh->e_ident[EI_DATA] != ELFDATA2LSB) {
        logk(KERN_ERR "ELF: not 64-bit little-endian\n");
        return 0;
    }

    /* Validate type. */
    if (eh->e_type != ET_EXEC) {
        logk(KERN_ERR "ELF: not ET_EXEC (type=%u)\n", eh->e_type);
        return 0;
    }

    /* Validate machine. */
    if (eh->e_machine != EM_CURRENT) {
        logk(KERN_ERR "ELF: wrong machine (got %u, want %d)\n", eh->e_machine, EM_CURRENT);
        return 0;
    }

    /* Validate program header table. */
    if (eh->e_phoff == 0 || eh->e_phnum == 0) {
        logk(KERN_ERR "ELF: no program headers\n");
        return 0;
    }
    if (eh->e_phoff + (size_t)eh->e_phnum * eh->e_phentsize > size) {
        logk(KERN_ERR "ELF: program headers out of bounds\n");
        return 0;
    }

    const Elf64_Phdr *phdr = (const Elf64_Phdr *)((const uint8_t *)image + eh->e_phoff);

    /* Load each PT_LOAD segment. */
    for (int i = 0; i < eh->e_phnum; i++) {
        if (phdr[i].p_type != PT_LOAD) continue;

        if (phdr[i].p_offset + phdr[i].p_filesz > size) {
            logk(KERN_ERR "ELF: segment %d file data out of bounds\n", i);
            return 0;
        }

        uint64_t vaddr  = phdr[i].p_vaddr;
        uint64_t filesz = phdr[i].p_filesz;
        uint64_t memsz  = phdr[i].p_memsz;
        uint64_t flags  = 0;
        if (phdr[i].p_flags & PF_R) flags |= VMM_MAP_READ;
        if (phdr[i].p_flags & PF_W) flags |= VMM_MAP_WRITE;
        if (phdr[i].p_flags & PF_X) flags |= VMM_MAP_EXEC;
        flags |= VMM_MAP_USER;

        /* Calculate how many pages we need. */
        uint64_t start_page = vaddr & ~((uint64_t)PMM_PAGE_SIZE - 1);
        uint64_t end_addr   = vaddr + memsz;
        uint64_t end_page   = (end_addr + PMM_PAGE_SIZE - 1) & ~((uint64_t)PMM_PAGE_SIZE - 1);
        size_t num_pages    = (end_page - start_page) / PMM_PAGE_SIZE;

        /* Allocate physical pages. */
        uint64_t phys = pmm_alloc_range(num_pages);
        if (phys == PMM_INVALID_PAGE) {
            logk(KERN_ERR "ELF: out of memory for segment %d (%u pages)\n", i, (unsigned)num_pages);
            return 0;
        }

        /* Convert physical → virtual via HHDM for memory access. */
        void *virt_base = phys_to_virt(phys);
        if (!virt_base) {
            logk(KERN_ERR "ELF: phys_to_virt failed for segment %d\n", i);
            return 0;
        }

        /* Zero the physical pages first (clean slate). */
        memset(virt_base, 0, num_pages * PMM_PAGE_SIZE);

        /* Copy file contents. */
        if (filesz > 0) {
            const uint8_t *src = (const uint8_t *)image + phdr[i].p_offset;
            uint8_t *dst = (uint8_t *)virt_base + (vaddr - start_page);
            memcpy(dst, src, filesz);
        }

        /* Map into user space. */
        if (!arch_task_map_user(page_table_root, start_page, phys, num_pages, flags)) {
            logk(KERN_ERR "ELF: failed to map segment %d\n", i);
            return 0;
        }

        /* Flush TLB for the mapped range. */
        for (size_t p = 0; p < num_pages; p++) {
            uint64_t va = start_page + p * PMM_PAGE_SIZE;
            asm volatile("invlpg (%0)" : : "r"(va) : "memory");
        }
    }

    return eh->e_entry;
}
