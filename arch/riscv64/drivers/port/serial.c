/*
 * Copyright (C) 2025 Roy Royty@hotmail.com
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
 * NS16550A-compatible UART driver (riscv64).
 *
 * The base address used to be hard-coded to 0x10000000, which only
 * happens to be correct for QEMU's `virt` machine. It is now obtained
 * from the device tree at boot via platdev.c.
 *
 * The NS16550A register file is byte-addressable. We use the THRE bit
 * of the LSR (Line Status Register) to know when the TX holding
 * register can accept another byte.
 */

#include "drivers/port/port.h"
#include "drivers/port/serial.h"
#include "kernel/devtree/platdev.h"
#include <stdint.h>

#define UART_TX    0x00
#define UART_LSR   0x05
#define UART_LSR_THRE (1u << 5)

static inline uint8_t uart_read8(serial_port_t base, uint32_t off) {
    return mmio_read8((uint64_t)(base + off));
}

static inline void uart_write8(serial_port_t base, uint32_t off, uint8_t val) {
    mmio_write8((uint64_t)(base + off), val);
}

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
    /* NS16550A on QEMU virt comes up working; we only disable the
     * interrupt-enable register so we never get spurious IRQs before
     * the interrupt controller is set up. */
    uart_write8(port, 0x01, 0x00);  /* IER = 0 */
}

void serial_putc(char c, serial_port_t port) {
    if (port == SERIAL_PORT_NONE) return;
    while (!(uart_read8(port, UART_LSR) & UART_LSR_THRE)) { /* spin */ }

    if (c == '\n') {
        uart_write8(port, UART_TX, '\r');
        while (!(uart_read8(port, UART_LSR) & UART_LSR_THRE)) { /* spin */ }
    }
    uart_write8(port, UART_TX, (uint8_t)c);
}

void serial_write(const char *buf, size_t len, serial_port_t port) {
    for (size_t i = 0; i < len; i++) {
        serial_putc(buf[i], port);
    }
}
