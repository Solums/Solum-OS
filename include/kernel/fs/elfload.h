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

/*
 * Load a statically-linked ELF64 binary into the user address space
 * rooted at `page_table_root`. Returns the entry-point virtual address,
 * or 0 on failure.
 */
uint64_t elf_load(const void *image, size_t size, uint64_t page_table_root);

#endif
