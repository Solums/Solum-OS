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
