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

#ifndef ELFLOAD_H
#define ELFLOAD_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

/*
 * ELF64 binary loader — Linux 1.0 binfmt_elf style.
 *
 * Two distinct object kinds can be loaded:
 *
 *   1. The MAIN PROGRAM. May be either:
 *        - ET_EXEC at a fixed vaddr (static or dynamically linked)
 *        - ET_DYN  (PIE) — a load_base is computed and applied.
 *      If the program contains a PT_INTERP segment, the interpreter
 *      path is written to `info->interp_path` (kernel-owned, NUL-
 *      terminated, max INTERP_PATH_MAX bytes) and the caller is
 *      responsible for loading the interpreter separately via
 *      elf_load_interp() and then jumping to its entry, not the
 *      program's entry.
 *
 *   2. The INTERPRETER (a.k.a. dynamic linker / ld.so). Always loaded
 *      with elf_load_interp() which accepts both ET_EXEC and ET_DYN.
 *      For ET_DYN, the interpreter is mapped at INTERP_LOAD_BASE so
 *      it doesn't collide with the main program.
 *
 * After loading, the caller must build the auxv vector on the user
 * stack using the values in `elf_load_info`. The required auxv
 * entries (AT_PHDR, AT_PHENT, AT_PHNUM, AT_ENTRY, AT_BASE, AT_PAGESZ,
 * AT_NULL) match what Linux 1.0's create_elf_tables() writes — see
 * fs/binfmt_elf.c.
 */

#define INTERP_PATH_MAX  128

/* Auxv types (subset of Linux's AT_*). */
#define AT_NULL     0
#define AT_PHDR     3   /* vaddr of program-header table (main program) */
#define AT_PHENT    4   /* sizeof(Elf64_Phdr) */
#define AT_PHNUM    5   /* number of program headers (main program) */
#define AT_PAGESZ   6   /* system page size */
#define AT_BASE     7   /* interpreter load base (0 if no interpreter) */
#define AT_FLAGS    8   /* flags (0) */
#define AT_ENTRY    9   /* main program entry point */

/* Fixed load address for the dynamic linker. The interpreter itself
 * can be ET_DYN; we pin it at a high address so it never collides
 * with the main program (which on x86-64 typically starts at 0x400000
 * for ET_EXEC or at 0x55... for ET_DYN/PIE — both well below this). */
#define INTERP_LOAD_BASE  0x7FFFE0000000ull

struct elf_load_info {
    /* Entry point of the loaded object. For a main program with an
     * interpreter, the caller jumps to interp_entry instead; this
     * field is still set to the program's own entry (it is exported
     * to the interpreter via AT_ENTRY in the auxv). */
    uint64_t entry;

    /* Page-aligned first address above the highest PT_LOAD segment.
     * Used as the initial brk base. */
    uint64_t brk_base;

    /* Virtual address of the program-header table (loaded in memory).
     * Used to build AT_PHDR. */
    uint64_t phdr_vaddr;

    /* Number and entry size of program headers. Used for AT_PHNUM /
     * AT_PHENT. */
    uint64_t phnum;
    uint64_t phent;

    /* Interpreter path copied out of PT_INTERP, NUL-terminated. Empty
     * string if the binary has no PT_INTERP (i.e., is fully static). */
    char interp_path[INTERP_PATH_MAX];

    /* Load base actually applied. For ET_EXEC this is 0; for ET_DYN
     * it is the offset we added to every p_vaddr. Useful for the
     * caller's logs and for AT_BASE of the interpreter itself. */
    uint64_t load_base;

    /* True if at least one PT_LOAD segment was successfully mapped. */
    bool loaded;
};

/*
 * Load a main ELF program. On success returns true and fills `info`.
 * On failure returns false (caller should destroy the partial address
 * space; we don't attempt partial cleanup inside the loader).
 */
bool elf_load_program(const void *image, size_t size,
                      uint64_t page_table_root,
                      struct elf_load_info *info);

/*
 * Load an ELF interpreter (dynamic linker). Same semantics as
 * elf_load_program but the load address is forced to `load_base`
 * (typically INTERP_LOAD_BASE). On success returns true and fills
 * `info`; on failure returns false.
 */
bool elf_load_interp(const void *image, size_t size,
                     uint64_t page_table_root,
                     uint64_t load_base,
                     struct elf_load_info *info);

/* -------- Backward compatibility wrappers -------- */

/* Legacy single-shot loader: loads an ET_EXEC (static) program and
 * returns its entry point, writing the brk base into *brk_base_out.
 * Used by code paths that don't yet care about interpreters. New
 * code should call elf_load_program() instead. */
uint64_t elf_load_with_brk(const void *image, size_t size,
                           uint64_t page_table_root,
                           uint64_t *brk_base_out);

uint64_t elf_load(const void *image, size_t size, uint64_t page_table_root);

#endif /* ELFLOAD_H */
