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
 * Serial port public interface.
 *
 * The legacy hardcoded COM port / MMIO base defines have been removed.
 * On x86_64 the COM1..COM4 I/O port numbers are still well-known
 * constants of the ISA bus, so they stay as `SERIAL_COM1`..`SERIAL_COM4`
 * — these are ISA-bus facts, not platform-specific guesses.
 *
 * On aarch64 and riscv64 there is no equivalent fixed convention. The
 * kernel therefore asks the device tree (via platdev.c) where the UART
 * lives, and serial_probe() picks up the first usable console UART
 * discovered there. Drivers continue to call serial_putc() with an
 * opaque `serial_port_t` handle returned by serial_probe().
 *
 * Consumers that still want a "default" handle (e.g. the TTY layer on
 * aarch64/riscv64 where there is no `console=ttyS0`-style enumeration)
 * can call serial_default_port() to obtain the probed one.
 */

#ifndef SERIAL_H
#define SERIAL_H

#include <stddef.h>
#include <stdint.h>

#if defined(__x86_64__)

/* ISA-bus COM port I/O addresses. These are hardware facts of the
 * PC-AT platform, not arbitrary hard-codes. */
#define SERIAL_COM1 0x3F8
#define SERIAL_COM2 0x2F8
#define SERIAL_COM3 0x3E8
#define SERIAL_COM4 0x2E8

/* On x86_64 we still use a u16 I/O port as the handle. */
typedef uint16_t serial_port_t;

/* Sentinel for "no port". */
#define SERIAL_PORT_NONE ((serial_port_t)0)

#elif defined(__aarch64__) || (defined(__riscv) && __riscv_xlen == 64)

/* On these architectures the handle is a CPU-physical MMIO base
 * address discovered at boot via the device tree. */
typedef uintptr_t serial_port_t;

#define SERIAL_PORT_NONE ((serial_port_t)0)

#endif

#define ANSI_RED    "\x1b[31m"
#define ANSI_GREEN  "\x1b[32m"
#define ANSI_YELLOW "\x1b[33m"
#define ANSI_BLUE   "\x1b[34m"
#define ANSI_DEFA   "\x1b[0m"

void serial_init(serial_port_t serial_port);
void serial_putc(char c, serial_port_t serial_port);
void serial_write(const char *buf, size_t len, serial_port_t serial_port);

#if defined(__aarch64__) || (defined(__riscv) && __riscv_xlen == 64)
/* Probe the device tree for the system console UART and return its
 * handle. Returns SERIAL_PORT_NONE if no UART was discovered. */
serial_port_t serial_probe(void);

/* Returns the most-recently-probed console port, or SERIAL_PORT_NONE. */
serial_port_t serial_default_port(void);
#endif

#endif
