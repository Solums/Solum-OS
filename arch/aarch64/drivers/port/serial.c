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
 * PL011 PrimeCell UART driver (aarch64).
 *
 * The base address is no longer a #define constant. It is obtained at
 * boot from the device tree (see platdev.c) and passed in as an opaque
 * `serial_port_t` handle.
 *
 * Register definitions follow the ARM PrimeCell PL011 Technical Reference
 * Manual (DDI0183). The same block is used by QEMU's `virt` machine.
 */

#include <stdint.h>
#include "drivers/port/port.h"
#include "drivers/port/serial.h"
#include "kernel/devtree/platdev.h"
#include "libc/string.h"

#define UART_DR    0x00
#define UART_FR    0x18
#define UART_IBRD  0x24
#define UART_FBRD  0x28
#define UART_LCRH  0x2C
#define UART_CR    0x30
#define UART_IMSC  0x38
#define UART_ICR   0x44
#define UART_FR_TXFF (1u << 5)

static inline uint32_t uart_read32(serial_port_t base, uint32_t off) {
    return mmio_read32((uint64_t)(base + off));
}

static inline void uart_write32(serial_port_t base, uint32_t off, uint32_t val) {
    mmio_write32((uint64_t)(base + off), val);
}

/* Last successfully probed port, so other subsystems can find a
 * console handle without re-probing. */
static serial_port_t g_default_port = SERIAL_PORT_NONE;

serial_port_t serial_probe(void) {
    const struct plat_dev *d = plat_dev_first_uart();
    if (!d || d->base == 0) return SERIAL_PORT_NONE;
    g_default_port = (serial_port_t)d->base;
    serial_init(g_default_port);
    return g_default_port;
}

serial_port_t serial_default_port(void) {
    return g_default_port;
}

void serial_init(serial_port_t port) {
    if (port == SERIAL_PORT_NONE) return;
    volatile uintptr_t *uart = (volatile uintptr_t *)port;

    /* PL011 default: 38400 baud, 8N1, FIFOs on. */
    uart[UART_CR   / 4] = 0;
    uart[UART_IBRD / 4] = 1;
    uart[UART_FBRD / 4] = 40;
    uart[UART_LCRH / 4] = (1u << 4) | (1u << 5) | (1u << 6);
    uart[UART_CR   / 4] = (1u << 0) | (1u << 8) | (1u << 9);
    uart[UART_ICR  / 4] = 0x7FF;
}

void serial_putc(char c, serial_port_t port) {
    if (port == SERIAL_PORT_NONE) return;
    while (uart_read32(port, UART_FR) & UART_FR_TXFF) { /* spin */ }

    if (c == '\n') {
        uart_write32(port, UART_DR, '\r');
        while (uart_read32(port, UART_FR) & UART_FR_TXFF) { /* spin */ }
    }
    uart_write32(port, UART_DR, (uint32_t)c);
}

void serial_write(const char *buf, size_t len, serial_port_t port) {
    for (size_t i = 0; i < len; i++) {
        serial_putc(buf[i], port);
    }
}
