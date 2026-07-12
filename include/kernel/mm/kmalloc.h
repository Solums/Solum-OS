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
 * Kernel heap (kmalloc / kfree).
 *
 * Allocator: segregated free lists by power-of-two bucket. Each
 * allocation is prefixed by a small header carrying the bucket index
 * and a magic; this lets kfree() find the right list without external
 * bookkeeping.
 *
 * The heap grows on demand: when a bucket's free list is empty, we
 * carve the next request out of a fresh page obtained via vmm_alloc_page.
 * Pages are never returned to the PMM; this is fine for a boot-time
 * allocator and can be replaced with a slab allocator later without
 * changing the public API.
 */

#ifndef KMALLOC_H
#define KMALLOC_H

#include <stddef.h>
#include <stdint.h>

/* Minimum alignment guarantee. */
#define KMALLOC_ALIGN 16

void  kmalloc_init(void);
void *kmalloc(size_t size);
void *kcalloc(size_t count, size_t size);
void  kfree(void *ptr);

/* Statistics. */
struct kmalloc_stats {
    uint64_t allocated_bytes;     /* live bytes handed out               */
    uint64_t allocated_count;     /* live allocations                    */
    uint64_t slab_bytes;          /* total backing pages, in bytes       */
};
struct kmalloc_stats kmalloc_stats(void);

#endif
