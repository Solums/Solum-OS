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
 * PS/2 keyboard driver (i8042 controller).
 *
 * The i8042 controller exposes two I/O ports:
 *   0x60 — data port (scan code read / write)
 *   0x64 — status register (read) / command register (write)
 *
 * On every key press/release, the controller generates IRQ1 (vector
 * 33 after PIC remap). The ISR reads port 0x60 to get the scan code
 * and acknowledges the interrupt.
 *
 * We use Scan Code Set 1 (the default). Each key press produces a
 * make code; release produces the same code with bit 7 set (0x80).
 * Extended keys are prefixed with 0xE0.
 *
 * The driver maintains a ring buffer of decoded ASCII characters.
 * keyboard_read() pops characters from this buffer. Special keys
 * (Shift, CapsLock, etc.) are tracked to modify the character set.
 */

#ifndef KEYBOARD_H
#define KEYBOARD_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define KBD_BUF_SIZE 256

/* Initialise the PS/2 keyboard controller and enable IRQ1. */
void keyboard_init(void);

/* IRQ1 handler — called by the interrupt subsystem. Reads the scan
 * code from port 0x60, decodes it, and pushes the resulting character
 * into the ring buffer. Returns IRQ_HANDLED. */
int keyboard_irq_handler(void *ctx);

/* Read up to `count` characters from the keyboard buffer into `buf`.
 * Blocks (spinning) until at least one character is available.
 * Returns the number of characters read. */
size_t keyboard_read(char *buf, size_t count);

/* Non-blocking: returns true if at least one character is available. */
bool keyboard_has_data(void);

#endif /* KEYBOARD_H */
