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
 * Minimal freestanding Flattened Device Tree (FDT) parser.
 *
 * The DTB blob is a sequence of big-endian 32-bit words. We parse it
 * in-place without copying. The struct block is a token stream:
 *
 *   FDT_BEGIN_NODE  <name padded to 4 bytes>
 *   ... property tokens and child begin/end tokens ...
 *   FDT_END_NODE
 *
 * Properties look like:
 *
 *   FDT_PROP  <len:u32>  <nameoff:u32>  <value padded to 4 bytes>
 *
 * where nameoff is an offset into the strings block.
 *
 * We pre-compute parent pointers for every node on first traversal so
 * the public API can navigate the tree cheaply thereafter.
 */

#include "kernel/devtree/fdt.h"
#include "libc/string.h"

/* -------- big-endian readers -------- */

static inline uint32_t be32_load(const void *p) {
    const uint8_t *b = (const uint8_t *)p;
    return ((uint32_t)b[0] << 24) |
           ((uint32_t)b[1] << 16) |
           ((uint32_t)b[2] <<  8) |
           ((uint32_t)b[3]);
}

static inline uint64_t be64_load(const void *p) {
    return ((uint64_t)be32_load(p) << 32) | be32_load((const uint8_t *)p + 4);
}

static inline uint32_t be32_swap(uint32_t v) {
    return ((v & 0xff) << 24) |
           ((v & 0xff00) << 8) |
           ((v & 0xff0000) >> 8) |
           ((v & 0xff000000u) >> 24);
}

/* -------- internal state -------- */

struct fdt_node {
    const char *name;          /* points into struct block */
    const uint32_t *props;     /* first FDT_PROP token after name */
    size_t prop_count;
    fdt_node_t parent;
    fdt_node_t first_child;
    fdt_node_t next_sibling;
};

/* We materialise the whole tree into a flat array on init. The DTB for
 * QEMU virt is small (< 100 nodes), so a static cap of 512 is plenty. */
#define FDT_MAX_NODES 512
static struct fdt_node fdt_node_pool[FDT_MAX_NODES];
static size_t fdt_node_count = 0;

static const uint8_t *fdt_struct = NULL;
static size_t fdt_struct_size = 0;
static const char *fdt_strings = NULL;
static size_t fdt_strings_size = 0;
static const struct fdt_reserve_entry *fdt_resv = NULL;
static const struct fdt_header *fdt_hdr = NULL;
static bool fdt_ready = false;

/* -------- low-level token stream helpers -------- */

static const uint32_t *skip_string(const uint32_t *p) {
    /* Strings in the struct block are NUL-terminated and padded to 4 bytes. */
    const char *s = (const char *)p;
    size_t len = strlen(s);
    size_t padded = (len + 4) & ~3u;
    return (const uint32_t *)((const uint8_t *)p + padded);
}

static const char *fdt_string(uint32_t off) {
    if (off >= fdt_strings_size) return NULL;
    return fdt_strings + off;
}

/* -------- tree materialisation -------- */

static fdt_node_t alloc_node(void) {
    if (fdt_node_count >= FDT_MAX_NODES) return NULL;
    struct fdt_node *n = &fdt_node_pool[fdt_node_count++];
    memset(n, 0, sizeof(*n));
    return n;
}

/* Parse one node starting at *pp. *pp is advanced past the node's
 * FDT_END_NODE. Returns the materialised node, or NULL on error. */
static fdt_node_t parse_node(const uint32_t **pp, fdt_node_t parent) {
    /* *pp currently points just after FDT_BEGIN_NODE. */
    const uint32_t *p = *pp;
    fdt_node_t node = alloc_node();
    if (!node) return NULL;

    node->name = (const char *)p;
    node->parent = parent;

    p = skip_string(p);

    /* Read properties and child nodes. */
    fdt_node_t prev_child = NULL;
    const uint32_t *first_prop = NULL;
    size_t prop_count = 0;

    for (;;) {
        uint32_t tok = be32_load(p);
        p++;

        if (tok == FDT_PROP) {
            if (!first_prop) first_prop = p - 1;  /* point at FDT_PROP itself */
            uint32_t len = be32_load(p); p++;
            uint32_t nameoff = be32_load(p); p++;
            (void)nameoff;
            /* value is `len` bytes, padded to 4. */
            size_t padded = (len + 3) & ~3u;
            p = (const uint32_t *)((const uint8_t *)p + padded);
            prop_count++;
        } else if (tok == FDT_NOP) {
            /* skip */
        } else if (tok == FDT_BEGIN_NODE) {
            fdt_node_t child = parse_node(&p, node);
            if (!child) return NULL;
            if (prev_child) prev_child->next_sibling = child;
            else node->first_child = child;
            prev_child = child;
        } else if (tok == FDT_END_NODE) {
            break;
        } else if (tok == FDT_END) {
            /* Malformed: hit END before END_NODE. */
            break;
        } else {
            /* Unknown token, abort. */
            return NULL;
        }
    }

    node->props = first_prop;
    node->prop_count = prop_count;
    *pp = p;
    return node;
}

static fdt_node_t fdt_root_node = NULL;

bool fdt_init(const void *dtb_ptr) {
    fdt_ready = false;
    fdt_node_count = 0;
    fdt_root_node = NULL;
    if (!dtb_ptr) return false;

    fdt_hdr = (const struct fdt_header *)dtb_ptr;
    if (be32_load(&fdt_hdr->magic) != FDT_MAGIC) return false;

    uint32_t struct_off = be32_load(&fdt_hdr->off_dt_struct);
    uint32_t struct_size = be32_load(&fdt_hdr->size_dt_struct);
    uint32_t strings_off = be32_load(&fdt_hdr->off_dt_strings);
    uint32_t strings_size = be32_load(&fdt_hdr->size_dt_strings);
    uint32_t resv_off = be32_load(&fdt_hdr->off_mem_rsvmap);

    const uint8_t *base = (const uint8_t *)dtb_ptr;
    fdt_struct = base + struct_off;
    fdt_struct_size = struct_size;
    fdt_strings = (const char *)(base + strings_off);
    fdt_strings_size = strings_size;
    fdt_resv = (const struct fdt_reserve_entry *)(base + resv_off);

    /* Walk tokens until we find FDT_BEGIN_NODE. */
    const uint32_t *p = (const uint32_t *)fdt_struct;
    const uint32_t *end = (const uint32_t *)(fdt_struct + fdt_struct_size);
    while (p < end) {
        uint32_t tok = be32_load(p);
        if (tok == FDT_BEGIN_NODE) {
            p++;
            fdt_root_node = parse_node(&p, NULL);
            break;
        } else if (tok == FDT_NOP) {
            p++;
        } else {
            break;
        }
    }

    if (!fdt_root_node) return false;
    fdt_ready = true;
    return true;
}

fdt_node_t fdt_get_root(void) {
    return fdt_ready ? fdt_root_node : NULL;
}

fdt_node_t fdt_first_child(fdt_node_t parent) {
    return parent ? parent->first_child : NULL;
}

fdt_node_t fdt_next_sibling(fdt_node_t node) {
    return node ? node->next_sibling : NULL;
}

fdt_node_t fdt_get_parent(fdt_node_t node) {
    return node ? node->parent : NULL;
}

size_t fdt_get_name(fdt_node_t node, char *buf, size_t buf_size) {
    if (!node) return 0;
    size_t len = strlen(node->name);
    if (buf && buf_size) {
        size_t copy = len < buf_size - 1 ? len : buf_size - 1;
        memcpy(buf, node->name, copy);
        buf[copy] = '\0';
    }
    return len;
}

const void *fdt_get_prop(fdt_node_t node, const char *name, size_t *len_out) {
    if (!node || !node->props) {
        if (len_out) *len_out = 0;
        return NULL;
    }
    const uint32_t *p = node->props;
    for (size_t i = 0; i < node->prop_count; i++) {
        /* p points at FDT_PROP token. */
        uint32_t tok = be32_load(p); p++;
        if (tok != FDT_PROP) break;
        uint32_t len = be32_load(p); p++;
        uint32_t nameoff = be32_load(p); p++;
        const char *pname = fdt_string(nameoff);
        if (pname && strcmp(pname, name) == 0) {
            if (len_out) *len_out = len;
            return p;
        }
        size_t padded = (len + 3) & ~3u;
        p = (const uint32_t *)((const uint8_t *)p + padded);
    }
    if (len_out) *len_out = 0;
    return NULL;
}

uint32_t fdt_get_prop_u32(fdt_node_t node, const char *name, uint32_t def) {
    size_t len;
    const void *v = fdt_get_prop(node, name, &len);
    if (!v || len < 4) return def;
    return be32_load(v);
}

uint64_t fdt_get_prop_u64(fdt_node_t node, const char *name, uint64_t def) {
    size_t len;
    const void *v = fdt_get_prop(node, name, &len);
    if (!v || len < 8) return def;
    return be64_load(v);
}

const char *fdt_get_prop_str(fdt_node_t node, const char *name, const char *def) {
    size_t len;
    const void *v = fdt_get_prop(node, name, &len);
    if (!v || len == 0) return def;
    return (const char *)v;
}

/* -------- cell-width aware reg decoding -------- */

static uint32_t parent_addr_cells(fdt_node_t node) {
    if (!node || !node->parent) return 2;  /* default per DT spec */
    return fdt_get_prop_u32(node->parent, "#address-cells", 2);
}

static uint32_t parent_size_cells(fdt_node_t node) {
    if (!node || !node->parent) return 1;  /* default per DT spec */
    return fdt_get_prop_u32(node->parent, "#size-cells", 1);
}

static uint64_t read_cells(const uint32_t *cells, uint32_t count) {
    uint64_t v = 0;
    for (uint32_t i = 0; i < count; i++) {
        v = (v << 32) | be32_load(cells + i);
    }
    return v;
}

bool fdt_get_reg(fdt_node_t node, size_t index, uint64_t *addr_out, uint64_t *size_out) {
    if (!node) return false;
    size_t len;
    const uint32_t *reg = (const uint32_t *)fdt_get_prop(node, "reg", &len);
    if (!reg) return false;

    uint32_t ac = parent_addr_cells(node);
    uint32_t sc = parent_size_cells(node);
    uint32_t pair = ac + sc;
    size_t total_cells = len / 4;
    if (pair == 0) return false;
    if (index >= total_cells / pair) return false;

    const uint32_t *base = reg + (index * pair);
    if (addr_out) *addr_out = read_cells(base, ac);
    if (size_out) *size_out = read_cells(base + ac, sc);
    return true;
}

/* -------- address translation through ranges -------- */

uint64_t fdt_translate_addr(fdt_node_t node, uint64_t local_addr) {
    if (!node) return local_addr;
    fdt_node_t parent = node->parent;
    if (!parent) return local_addr;

    /* Look for a "ranges" property on the *parent*? No — on the node
     * itself, per the devicetree spec: a node's `ranges` property
     * describes how its children's addresses map into its own address
     * space. So when translating a local address that belongs to `node`,
     * we look at `node`'s own `ranges`. */
    size_t rlen;
    const uint32_t *ranges = (const uint32_t *)fdt_get_prop(node, "ranges", &rlen);
    if (!ranges || rlen == 0) {
        /* No ranges = identity mapping (or empty mapping). Pass through. */
        return local_addr;
    }

    uint32_t ca = parent_addr_cells(node);   /* child address cells = our addr cells */
    uint32_t pa = parent_addr_cells(parent); /* parent address cells */
    uint32_t cs = parent_size_cells(node);   /* length cells */
    uint32_t entry = ca + pa + cs;
    size_t entries = (rlen / 4) / entry;

    for (size_t i = 0; i < entries; i++) {
        const uint32_t *e = ranges + i * entry;
        uint64_t child_base = read_cells(e, ca);
        uint64_t parent_base = read_cells(e + ca, pa);
        uint64_t size = read_cells(e + ca + pa, cs);
        if (local_addr >= child_base && local_addr < child_base + size) {
            return parent_base + (local_addr - child_base);
        }
    }
    return local_addr;
}

/* -------- search helpers -------- */

static fdt_node_t find_by_compatible_recursive(fdt_node_t node, const char *compat) {
    if (!node) return NULL;
    size_t len;
    const char *p = (const char *)fdt_get_prop(node, "compatible", &len);
    if (p && len > 0) {
        /* compatible is a NUL-separated list. */
        size_t i = 0;
        while (i < len) {
            const char *entry = p + i;
            size_t elen = strlen(entry);
            if (strcmp(entry, compat) == 0) return node;
            i += elen + 1;
        }
    }
    for (fdt_node_t c = fdt_first_child(node); c; c = fdt_next_sibling(c)) {
        fdt_node_t hit = find_by_compatible_recursive(c, compat);
        if (hit) return hit;
    }
    return NULL;
}

fdt_node_t fdt_find_by_compatible(const char *compatible) {
    if (!fdt_ready || !compatible) return NULL;
    return find_by_compatible_recursive(fdt_root_node, compatible);
}

fdt_node_t fdt_find_by_path(const char *path) {
    if (!fdt_ready || !path || path[0] != '/') return NULL;
    fdt_node_t cur = fdt_root_node;
    const char *p = path + 1;
    while (*p && cur) {
        const char *slash = p;
        while (*slash && *slash != '/') slash++;
        size_t seg_len = slash - p;
        if (seg_len == 0) { p = slash; continue; }

        fdt_node_t next = NULL;
        for (fdt_node_t c = fdt_first_child(cur); c; c = fdt_next_sibling(c)) {
            /* Compare only up to the '@' in the node name (unit address). */
            const char *name = c->name;
            size_t name_len = 0;
            while (name[name_len] && name[name_len] != '@') name_len++;
            if (name_len == seg_len && strncmp(name, p, seg_len) == 0) {
                next = c;
                break;
            }
        }
        cur = next;
        p = slash;
        if (*p == '/') p++;
    }
    return cur;
}

/* -------- reservation + memory iteration -------- */

bool fdt_iterate_resvmem(size_t index, uint64_t *addr_out, uint64_t *size_out) {
    if (!fdt_ready || !fdt_resv) return false;
    const struct fdt_reserve_entry *e = fdt_resv + index;
    /* End of list is a zero entry. */
    uint64_t a = be64_load(&e->address);
    uint64_t s = be64_load(&e->size);
    if (a == 0 && s == 0) return false;
    if (addr_out) *addr_out = a;
    if (size_out) *size_out = s;
    return true;
}

bool fdt_iterate_memory(size_t index, uint64_t *addr_out, uint64_t *size_out) {
    if (!fdt_ready) return false;
    /* Walk children of root looking for memory@* or memory nodes. */
    size_t seen = 0;
    for (fdt_node_t n = fdt_first_child(fdt_root_node); n; n = fdt_next_sibling(n)) {
        const char *name = n->name;
        /* Match "memory" or "memory@..." */
        if (strncmp(name, "memory", 6) != 0) continue;
        if (name[6] != '\0' && name[6] != '@') continue;

        /* Must have a "reg" or "device_type" == "memory". */
        const char *dtype = fdt_get_prop_str(n, "device_type", NULL);
        (void)dtype; /* tolerate absence; node name match is enough */

        /* Iterate reg entries. */
        size_t len;
        const uint32_t *reg = (const uint32_t *)fdt_get_prop(n, "reg", &len);
        if (!reg) continue;
        uint32_t ac = parent_addr_cells(n);
        uint32_t sc = parent_size_cells(n);
        uint32_t pair = ac + sc;
        if (pair == 0) continue;
        size_t entries = (len / 4) / pair;

        for (size_t i = 0; i < entries; i++) {
            if (seen == index) {
                uint64_t a = read_cells(reg + i * pair, ac);
                uint64_t s = read_cells(reg + i * pair + ac, sc);
                if (addr_out) *addr_out = fdt_translate_addr(n, a);
                if (size_out) *size_out = s;
                return true;
            }
            seen++;
        }
    }
    return false;
}
