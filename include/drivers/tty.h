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

#ifndef TTY_H
#define TTY_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

/* Ring buffer is sized as a power of two for fast modulo. */
#define TTY_BUFFER_SIZE 65536

/* Number of simultaneously-tracked serial ports (per the cmdline
 * parsing logic in tty.c). */
#define MAX_SERIAL_DEVS 4

/* ANSI colour palette indices. Standard + bright variants. */
typedef enum {
    TTY_COLOR_BLACK   = 0,
    TTY_COLOR_RED     = 1,
    TTY_COLOR_GREEN   = 2,
    TTY_COLOR_YELLOW  = 3,
    TTY_COLOR_BLUE    = 4,
    TTY_COLOR_MAGENTA = 5,
    TTY_COLOR_CYAN    = 6,
    TTY_COLOR_WHITE   = 7,
    TTY_COLOR_BRIGHT_BLACK   = 8,
    TTY_COLOR_BRIGHT_RED     = 9,
    TTY_COLOR_BRIGHT_GREEN   = 10,
    TTY_COLOR_BRIGHT_YELLOW  = 11,
    TTY_COLOR_BRIGHT_BLUE    = 12,
    TTY_COLOR_BRIGHT_MAGENTA = 13,
    TTY_COLOR_BRIGHT_CYAN    = 14,
    TTY_COLOR_BRIGHT_WHITE   = 15,
    TTY_COLOR_COUNT
} tty_color_t;

/* Subsystem lifecycle. */
void tty_init(void);

/* Output primitives. All are lock-protected; callers do not need to
 * hold any lock. Returns the number of bytes written. */
int   tty_putc (char c);
int   tty_write(const char *buf, size_t len);
int   tty_puts (const char *s);

/* Block until the ring buffer is fully drained to all sinks. */
void  tty_flush(void);

/* Returns the number of bytes currently buffered. */
size_t tty_buffer_usage(void);

/* ANSI colour helpers — emit the escape sequence for the given colour
 * (or reset to default). The sink must understand ANSI; on raw serial
 * ports the bytes pass through unchanged. */
void tty_set_color(tty_color_t color);
void tty_reset_color(void);

/* -------- input API -------- */

/* Push a character into the unified input ring (called from keyboard
 * and serial IRQ handlers). */
void tty_input_push(char c);

/* Read up to count characters from the input ring. Blocks (with
 * yield) until at least one character is available. */
size_t tty_input_read(char *buf, size_t count);

/* Non-blocking: check if input data is available. */
bool tty_input_has_data(void);

/* Set the foreground task PID. ^C (0x03) is delivered as SIGINT to
 * this task instead of being queued as a raw byte. Set to 0 to
 * disable (input goes to whoever reads). */
void tty_set_foreground(uint64_t pid);
uint64_t tty_get_foreground(void);

#endif
