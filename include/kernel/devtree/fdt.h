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
 * Flattened Device Tree (FDT / DTB) parser.
 *
 * This module is the single source of truth for "where is device X?" on
 * aarch64 and riscv64. It replaces the previous practice of hard-coding
 * QEMU-virt MMIO base addresses (e.g. 0x09000000 for the PL011 UART on
 * aarch64, 0x10000000 for the NS16550 UART on riscv64) in arch headers.
 *
 * The DTB is handed to us by Limine via the `limine_dtb_request`. We parse
 * the binary FDT format (magic 0xd00dfeed) directly, without any external
 * libfdt dependency, so the kernel remains freestanding.
 *
 * Reference: Devicetree Specification v0.4.
 */

#ifndef FDT_H
#define FDT_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

/* FDT header (big-endian on disk). */
struct fdt_header {
    uint32_t magic;
    uint32_t totalsize;
    uint32_t off_dt_struct;
    uint32_t off_dt_strings;
    uint32_t off_mem_rsvmap;
    uint32_t version;
    uint32_t last_comp_version;
    uint32_t boot_cpuid_phys;
    uint32_t size_dt_strings;
    uint32_t size_dt_struct;
};

/* FDT structure-block tokens (big-endian). */
#define FDT_BEGIN_NODE  0x00000001u
#define FDT_END_NODE    0x00000002u
#define FDT_PROP        0x00000003u
#define FDT_NOP         0x00000004u
#define FDT_END         0x00000009u

#define FDT_MAGIC       0xd00dfeedu
#define FDT_MAX_DEPTH   32

/* A handle to an open node, used for iteration. */
typedef struct fdt_node *fdt_node_t;

/* Reservation entry (memory regions the kernel must not touch). */
struct fdt_reserve_entry {
    uint64_t address;
    uint64_t size;
};

/**
 * fdt_init - initialise the parser with a pointer to a DTB in memory.
 * Returns true on success (magic + version check passed).
 * The pointer is kept by reference; the caller must keep the DTB alive.
 */
bool fdt_init(const void *dtb_ptr);

/**
 * fdt_get_root - returns a handle for the root node ("/").
 * Returns NULL if fdt_init has not been called or failed.
 */
fdt_node_t fdt_get_root(void);

/**
 * fdt_find_by_path - walk an absolute path like "/aliases/serial0".
 * Returns NULL if the path does not exist.
 */
fdt_node_t fdt_find_by_path(const char *path);

/**
 * fdt_find_by_compatible - depth-first search the whole tree for the
 * first node whose "compatible" property contains `compatible` as one
 * of its comma-separated entries.
 */
fdt_node_t fdt_find_by_compatible(const char *compatible);

/**
 * fdt_first_child / fdt_next_sibling - iterate over child nodes.
 * Usage:
 *   for (fdt_node_t c = fdt_first_child(parent); c; c = fdt_next_sibling(c)) { ... }
 */
fdt_node_t fdt_first_child(fdt_node_t parent);
fdt_node_t fdt_next_sibling(fdt_node_t node);

/**
 * fdt_get_parent - returns the parent of `node`, or NULL for the root.
 */
fdt_node_t fdt_get_parent(fdt_node_t node);

/**
 * fdt_get_name - copies the node's unit name (without the leading slash)
 * into `buf`. Returns the name length, or 0 on failure. `buf` will be
 * NUL-terminated. Pass NULL/0 to just query the length.
 */
size_t fdt_get_name(fdt_node_t node, char *buf, size_t buf_size);

/**
 * fdt_get_prop - look up a property by name. Returns a pointer to the
 * property value (length `*len_out` bytes) or NULL if not present.
 * The pointer is valid for the lifetime of the DTB.
 */
const void *fdt_get_prop(fdt_node_t node, const char *name, size_t *len_out);

/**
 * Convenience readers built on fdt_get_prop.
 */
uint32_t fdt_get_prop_u32(fdt_node_t node, const char *name, uint32_t def);
uint64_t fdt_get_prop_u64(fdt_node_t node, const char *name, uint64_t def);
const char *fdt_get_prop_str(fdt_node_t node, const char *name, const char *def);

/**
 * fdt_get_reg - decode a "reg" property at a given index.
 * DTBs encode reg as pairs of (address, size) cells where the cell widths
 * are specified by the parent's #address-cells and #size-cells properties.
 *
 * Returns true if the index was decoded, false otherwise.
 */
bool fdt_get_reg(fdt_node_t node, size_t index, uint64_t *addr_out, uint64_t *size_out);

/**
 * fdt_translate_addr - walk up the tree applying "ranges" mappings to
 * translate a child's bus address into a parent (eventually CPU-physical)
 * address. For nodes with no `ranges` property, the address is passed
 * through unchanged.
 */
uint64_t fdt_translate_addr(fdt_node_t node, uint64_t local_addr);

/**
 * fdt_iterate_resvmem - iterate over the memory-reservation block.
 * Call with index = 0, 1, 2, ... until it returns false.
 */
bool fdt_iterate_resvmem(size_t index, uint64_t *addr_out, uint64_t *size_out);

/**
 * fdt_iterate_memory - iterate over all "memory@..." nodes and the
 * /memory node, yielding usable RAM ranges. Handles both the simple
 * `reg = <addr size>` form and the `reg = <addr size addr size ...>`
 * form for sparse memory banks. Returns false when iteration ends.
 *
 * The iteration state is internal; call with index = 0 to start.
 */
bool fdt_iterate_memory(size_t index, uint64_t *addr_out, uint64_t *size_out);

#endif /* FDT_H */
