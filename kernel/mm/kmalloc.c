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

#include <stdint.h>
#include "kernel/mm/kmalloc.h"
#include "kernel/mm/vmm.h"
#include "kernel/mm/pmm.h"
#include "libc/string.h"
#include "kernel/msg/printk.h"
#include "kernel/msg/logk.h"

/* Bucket cutoffs (bytes). The smallest bucket must be large enough to
 * hold our 16-byte header plus a 16-byte payload (so the free-list
 * next-pointer fits in a freed block). Buckets larger than PMM_PAGE_SIZE/2
 * are never used for slab allocation — allocations that big go through
 * the direct-page path instead. */
#define KM_MIN_BUCKET 32
#define KM_NUM_BUCKETS 8   /* 32, 64, 128, 256, 512, 1024, 2048, 4096 */

#define KM_MAGIC 0x4B4D414C7548u   /* "KMALluH" */

struct km_header {
    uint64_t magic;
    uint16_t bucket;        /* index into km_buckets[]; 0xFFFF = direct page */
    uint16_t pad;
    uint32_t size;          /* requested size, for stats */
};

struct km_block {
    struct km_header hdr;
    union {
        uint8_t data[0];
        struct km_block *next;
    };
};

/* Bucket sizes (bytes). All must be <= PMM_PAGE_SIZE so that at least
 * one block fits per page. 8192 is intentionally excluded because
 * 4096/8192 = 0 blocks per page — allocations > 4096 go through the
 * direct page-allocation path instead. */
static const size_t km_buckets[KM_NUM_BUCKETS] = {
    32, 64, 128, 256, 512, 1024, 2048, 4096
};

static struct km_block *km_free_lists[KM_NUM_BUCKETS];
static struct kmalloc_stats km_stats;

static int bucket_for(size_t size) {
    for (int i = 0; i < KM_NUM_BUCKETS; i++) {
        if (km_buckets[i] >= size + sizeof(struct km_header)) return i;
    }
    return -1;   /* too big: use direct page allocation */
}

void kmalloc_init(void) {
    for (int i = 0; i < KM_NUM_BUCKETS; i++) km_free_lists[i] = NULL;
    memset(&km_stats, 0, sizeof(km_stats));
    logk(KERN_INFO "KMALLOC: ready (buckets 32..%u bytes, direct page alloc above)\n",
           (unsigned)km_buckets[KM_NUM_BUCKETS - 1]);
}

/* Allocate a fresh page, slice it into blocks of `block_size` bytes,
 * and link them into the bucket's free list. */
static bool refill_bucket(int bucket) {
    size_t block_size = km_buckets[bucket];
    size_t blocks_per_page = PMM_PAGE_SIZE / block_size;
    if (blocks_per_page == 0) return false;

    uint64_t page = vmm_alloc_page(VMM_PROT_KERNEL_RW);
    if (page == 0) return false;

    for (size_t i = 0; i < blocks_per_page; i++) {
        struct km_block *b = (struct km_block *)(page + i * block_size);
        b->hdr.magic = 0;
        b->hdr.bucket = (uint16_t)bucket;
        b->hdr.size = 0;
        b->next = km_free_lists[bucket];
        km_free_lists[bucket] = b;
    }
    km_stats.slab_bytes += PMM_PAGE_SIZE;
    return true;
}

void *kmalloc(size_t size) {
    if (size == 0) return NULL;
    int bucket = bucket_for(size);
    if (bucket < 0) {
        /* Direct allocation: round up to whole pages. The VMM pool is
         * contiguous, so calling vmm_alloc_page N times yields N
         * contiguous kernel VA pages. */
        size_t pages = (size + sizeof(struct km_header) + PMM_PAGE_SIZE - 1) / PMM_PAGE_SIZE;
        uint64_t va = vmm_alloc_page(VMM_PROT_KERNEL_RW);
        if (va == 0) return NULL;
        /* Allocate the remaining pages. If any fails, free what we
         * have allocated so far and bail. */
        for (size_t i = 1; i < pages; i++) {
            uint64_t p = vmm_alloc_page(VMM_PROT_KERNEL_RW);
            if (p == 0) {
                /* Free the pages we already allocated. */
                for (size_t j = 0; j < i; j++) {
                    vmm_free_page(va + j * PMM_PAGE_SIZE);
                }
                return NULL;
            }
            /* Sanity check: pool must be contiguous. */
            if (p != va + i * PMM_PAGE_SIZE) {
                /* Contiguity broken — shouldn't happen. Free and bail. */
                vmm_free_page(p);
                for (size_t j = 0; j < i; j++) {
                    vmm_free_page(va + j * PMM_PAGE_SIZE);
                }
                return NULL;
            }
        }
        struct km_header *h = (struct km_header *)va;
        h->magic = KM_MAGIC;
        h->bucket = 0xFFFF;
        h->size = (uint32_t)size;
        km_stats.allocated_bytes += pages * PMM_PAGE_SIZE;
        km_stats.allocated_count++;
        km_stats.slab_bytes += pages * PMM_PAGE_SIZE;
        return (void *)((uint8_t *)va + sizeof(struct km_header));
    }

    if (!km_free_lists[bucket]) {
        if (!refill_bucket(bucket)) return NULL;
    }

    struct km_block *b = km_free_lists[bucket];
    km_free_lists[bucket] = b->next;
    b->hdr.magic = KM_MAGIC;
    b->hdr.bucket = (uint16_t)bucket;
    b->hdr.size = (uint32_t)size;
    km_stats.allocated_bytes += km_buckets[bucket];
    km_stats.allocated_count++;
    return (void *)b->data;
}

void *kcalloc(size_t count, size_t size) {
    size_t total = count * size;
    /* Overflow check. */
    if (count != 0 && total / count != size) return NULL;
    void *p = kmalloc(total);
    if (p) memset(p, 0, total);
    return p;
}

void kfree(void *ptr) {
    if (!ptr) return;
    struct km_header *h = (struct km_header *)((uint8_t *)ptr - sizeof(struct km_header));
    if (h->magic != KM_MAGIC) {
        logk(KERN_ERR "kfree: bad magic %lX on %p\n", h->magic, ptr);
        return;
    }
    h->magic = 0;

    if (h->bucket == 0xFFFF) {
        /* Direct page allocation. Find the page count from the size. */
        /* We didn't store the page count; recompute from the requested size. */
        size_t pages = (h->size + sizeof(struct km_header) + PMM_PAGE_SIZE - 1) / PMM_PAGE_SIZE;
        km_stats.allocated_bytes -= pages * PMM_PAGE_SIZE;
        km_stats.slab_bytes -= pages * PMM_PAGE_SIZE;
        for (size_t i = 0; i < pages; i++) {
            vmm_free_page((uint64_t)h + i * PMM_PAGE_SIZE);
        }
        km_stats.allocated_count--;
        return;
    }

    int bucket = h->bucket;
    km_stats.allocated_bytes -= km_buckets[bucket];
    km_stats.allocated_count--;
    struct km_block *b = (struct km_block *)h;
    b->next = km_free_lists[bucket];
    km_free_lists[bucket] = b;
}

struct kmalloc_stats kmalloc_stats(void) {
    return km_stats;
}
