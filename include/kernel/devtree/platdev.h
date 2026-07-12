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
 * Platform device discovery.
 *
 * Bridges between the FDT parser and arch-specific device drivers. A
 * "platform device" here is any MMIO device described by the device
 * tree. Each entry bundles the info a driver actually needs:
 *
 *   - a CPU-physical base address (already translated through `ranges`)
 *   - a register-window size (advisory; drivers may ignore)
 *   - the interrupt number the device raises on the interrupt controller
 *     (already translated through interrupt-map; -1 if none)
 *   - a copy of the "compatible" string for driver matching
 *
 * Drivers should call plat_dev_init() early, then plat_dev_lookup() to
 * find a device whose compatible list contains a string they recognise.
 *
 * On x86_64 this layer is a no-op (x86 uses ACPI/PNP, not DT), so the
 * implementation is conditionally compiled.
 */

#ifndef PLATDEV_H
#define PLATDEV_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define PLAT_DEV_MAX          64
#define PLAT_DEV_COMPAT_LEN   128
#define PLAT_IRQ_NONE         ((int32_t)-1)

struct plat_dev {
    bool      valid;
    char      compatible[PLAT_DEV_COMPAT_LEN]; /* first entry of compatible list */
    uint64_t  base;        /* CPU-physical MMIO base (translated through ranges) */
    uint64_t  size;        /* register window size from `reg` */
    int32_t   irq;         /* interrupt source, or PLAT_IRQ_NONE */
};

/**
 * plat_dev_init - walk the device tree once, populating the device
 * table. Must be called after fdt_init() and before any driver probe.
 * Returns the number of devices discovered.
 */
size_t plat_dev_init(void);

/**
 * plat_dev_count - number of valid devices in the table.
 */
size_t plat_dev_count(void);

/**
 * plat_dev_get - get device by index, or NULL.
 */
const struct plat_dev *plat_dev_get(size_t index);

/**
 * plat_dev_lookup - find first device whose `compatible` property
 * contains `compatible` as one of its NUL-separated entries. Returns
 * NULL if not found.
 */
const struct plat_dev *plat_dev_lookup(const char *compatible);

/**
 * plat_dev_first_uart - convenience: returns the first UART-style
 * device the kernel should use as the system console. Picks PL011 on
 * aarch64 and NS16550 on riscv64. Returns NULL if none.
 */
const struct plat_dev *plat_dev_first_uart(void);

#endif /* PLATDEV_H */
