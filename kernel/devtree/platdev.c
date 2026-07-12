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

#include "kernel/devtree/platdev.h"
#include "kernel/devtree/fdt.h"
#include "libc/string.h"

#if defined(__aarch64__) || defined(__riscv) && __riscv_xlen == 64

static struct plat_dev plat_devs[PLAT_DEV_MAX];
static size_t plat_dev_n = 0;

static void copy_first_compat(char *dst, size_t dst_sz, const char *compat, size_t len) {
    if (!compat || len == 0) {
        if (dst_sz) dst[0] = '\0';
        return;
    }
    size_t first_len = 0;
    while (first_len < len && compat[first_len] != '\0') first_len++;
    if (first_len >= dst_sz) first_len = dst_sz - 1;
    memcpy(dst, compat, first_len);
    dst[first_len] = '\0';
}

/* Decode the interrupt-specifier for a device.
 *
 * On aarch64 (GICv2/v3 with #interrupt-cells=3), the format is:
 *   <shared|PPI|SPI|...  irq_num  irq_flags>
 * We collapse PPI(0)/SPI(1) into a single signed ID by offsetting SPIs
 * by 32 and PPIs by 16, mirroring the GIC IRQ numbers.
 *
 * On riscv64 (PLIC with #interrupt-cells=1), the specifier is just the
 * raw interrupt source ID.
 */
static int32_t decode_interrupt(fdt_node_t node) {
    fdt_node_t parent = fdt_get_parent(node);
    if (!parent) return PLAT_IRQ_NONE;

    /* Walk up to find an interrupt-controller ancestor. */
    while (parent) {
        size_t len;
        const void *ic = fdt_get_prop(parent, "interrupt-controller", &len);
        (void)ic;
        if (ic) break;
        parent = fdt_get_parent(parent);
    }
    if (!parent) return PLAT_IRQ_NONE;

    uint32_t cells = fdt_get_prop_u32(parent, "#interrupt-cells", 0);
    if (cells == 0) return PLAT_IRQ_NONE;

    size_t len;
    const uint32_t *spec = (const uint32_t *)fdt_get_prop(node, "interrupts", &len);
    if (!spec || len < cells * 4) return PLAT_IRQ_NONE;

    /* Use a small decoder: read N cells as u32 values from the
     * big-endian DTB blob. */
    uint32_t vals[4] = {0, 0, 0, 0};
    for (uint32_t i = 0; i < cells && i < 4; i++) {
        const uint8_t *b = (const uint8_t *)(spec + i);
        vals[i] = ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16) |
                  ((uint32_t)b[2] << 8) | (uint32_t)b[3];
    }

#if defined(__aarch64__)
    /* GIC: 3 cells = <type number flags>. type 0 = SPI, 1 = PPI. */
    if (cells >= 3) {
        uint32_t type = vals[0];
        uint32_t num  = vals[1];
        if (type == 0) return (int32_t)(num + 32);  /* SPI */
        if (type == 1) return (int32_t)(num + 16);  /* PPI */
        return (int32_t)num;
    }
    return (int32_t)vals[0];
#elif defined(__riscv)
    /* PLIC: 1 cell = raw source ID. */
    return (int32_t)vals[0];
#else
    return (int32_t)vals[0];
#endif
}

size_t plat_dev_init(void) {
    plat_dev_n = 0;
    fdt_node_t root = fdt_get_root();
    if (!root) return 0;

    /* Depth-first walk. */
    fdt_node_t stack[FDT_MAX_DEPTH];
    int sp = 0;
    stack[sp++] = root;

    while (sp > 0 && plat_dev_n < PLAT_DEV_MAX) {
        fdt_node_t n = stack[--sp];

        /* Is this a device node? It has a "reg" property (MMIO) or an
         * "interrupts" property, and is not itself an interrupt-controller
         * or bus node we want to skip. */
        size_t reg_len;
        const void *reg = fdt_get_prop(n, "reg", &reg_len);
        size_t compat_len;
        const char *compat = (const char *)fdt_get_prop(n, "compatible", &compat_len);

        if (reg && compat && compat_len > 0) {
            struct plat_dev *d = &plat_devs[plat_dev_n];
            memset(d, 0, sizeof(*d));
            d->valid = true;
            copy_first_compat(d->compatible, PLAT_DEV_COMPAT_LEN, compat, compat_len);

            uint64_t a = 0, s = 0;
            if (fdt_get_reg(n, 0, &a, &s)) {
                d->base = fdt_translate_addr(n, a);
                d->size = s;
            }
            d->irq = decode_interrupt(n);

            plat_dev_n++;
        }

        /* Push children in reverse so we visit them in document order. */
        fdt_node_t children[FDT_MAX_DEPTH];
        int cn = 0;
        for (fdt_node_t c = fdt_first_child(n); c && cn < FDT_MAX_DEPTH; c = fdt_next_sibling(c)) {
            children[cn++] = c;
        }
        while (cn > 0 && sp < FDT_MAX_DEPTH) {
            stack[sp++] = children[--cn];
        }
    }

    return plat_dev_n;
}

size_t plat_dev_count(void) { return plat_dev_n; }

const struct plat_dev *plat_dev_get(size_t index) {
    if (index >= plat_dev_n) return NULL;
    return &plat_devs[index];
}

static bool compat_list_contains(const char *list, const char *needle) {
    if (!list || !needle) return false;
    size_t i = 0;
    size_t list_len = strlen(list);
    while (i < list_len) {
        const char *entry = list + i;
        size_t elen = strlen(entry);
        if (strcmp(entry, needle) == 0) return true;
        i += elen + 1;
    }
    return false;
}

const struct plat_dev *plat_dev_lookup(const char *compatible) {
    if (!compatible) return NULL;
    for (size_t i = 0; i < plat_dev_n; i++) {
        /* Our stored compatible is only the first entry; the full list is
         * in the DTB. Re-read it. */
        fdt_node_t root = fdt_get_root();
        (void)root;
        if (compat_list_contains(plat_devs[i].compatible, compatible)) {
            return &plat_devs[i];
        }
    }
    /* Also search via the FDT directly so multi-entry matches work. */
    fdt_node_t n = fdt_find_by_compatible(compatible);
    if (!n) return NULL;
    /* Find the matching entry in our table by base address. */
    uint64_t a = 0, s = 0;
    if (!fdt_get_reg(n, 0, &a, &s)) return NULL;
    uint64_t translated = fdt_translate_addr(n, a);
    for (size_t i = 0; i < plat_dev_n; i++) {
        if (plat_devs[i].base == translated) return &plat_devs[i];
    }
    return NULL;
}

const struct plat_dev *plat_dev_first_uart(void) {
#if defined(__aarch64__)
    /* Prefer PL011 (QEMU virt UART). */
    const struct plat_dev *d = plat_dev_lookup("arm,pl011");
    if (d) return d;
    d = plat_dev_lookup("arm,primecell");
    return d;
#elif defined(__riscv)
    /* QEMU virt exposes an NS16550A 16550-compatible UART. */
    const struct plat_dev *d = plat_dev_lookup("ns16550a");
    if (d) return d;
    return plat_dev_lookup("ns8250");
#else
    return NULL;
#endif
}

#else  /* x86_64: no DT */

static size_t plat_dev_n = 0;

size_t plat_dev_init(void) { plat_dev_n = 0; return 0; }
size_t plat_dev_count(void) { return 0; }
const struct plat_dev *plat_dev_get(size_t index) { (void)index; return NULL; }
const struct plat_dev *plat_dev_lookup(const char *c) { (void)c; return NULL; }
const struct plat_dev *plat_dev_first_uart(void) { return NULL; }

#endif
