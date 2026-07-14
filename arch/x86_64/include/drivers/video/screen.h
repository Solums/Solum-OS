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

#ifndef SCREEN_H
#define SCREEN_H

#include <stdint.h>
#include <stddef.h>

/* Colour palette (RGB). */
#define VIDEO_BLACK         0x000000
#define VIDEO_WHITE         0xFFFFFF
#define VIDEO_RED           0xFF0000
#define VIDEO_GREEN         0x00FF00
#define VIDEO_BLUE          0x0000FF
#define VIDEO_YELLOW        0xFFFF00
#define VIDEO_MAGENTA       0xFF00FF
#define VIDEO_CYAN          0x00FFFF

/* ANSI 8-colour palette (SGR 30-37). */
#define VIDEO_ANSI_BLACK    0xAAAAAA   /* dark grey on black bg for readability */
#define VIDEO_ANSI_RED      0xFF5555
#define VIDEO_ANSI_GREEN    0x55FF55
#define VIDEO_ANSI_YELLOW   0xFFFF55
#define VIDEO_ANSI_BLUE     0x5555FF
#define VIDEO_ANSI_MAGENTA  0xFF55FF
#define VIDEO_ANSI_CYAN     0x55FFFF
#define VIDEO_ANSI_WHITE    0xFFFFFF

/* Bright variants (SGR 90-97). */
#define VIDEO_ANSI_BBLACK   0xAAAAAA
#define VIDEO_ANSI_BRED     0xFF8888
#define VIDEO_ANSI_BGREEN   0x88FF88
#define VIDEO_ANSI_BYELLOW  0xFFFF88
#define VIDEO_ANSI_BBLUE    0x8888FF
#define VIDEO_ANSI_BMAGENTA 0xFF88FF
#define VIDEO_ANSI_BCYAN    0x88FFFF
#define VIDEO_ANSI_BWHITE   0xFFFFFF

/* Glyph metrics. */
#define CHAR_WIDTH          8
#define CHAR_HEIGHT         16
#define W_SPACING           2
#define H_SPACING           4
#define CHAR_W              (CHAR_WIDTH + W_SPACING)
#define CHAR_H              (CHAR_HEIGHT + H_SPACING)
#define SCREEN_MARGIN       5

/* Framebuffer state (read by tty.c). */
extern struct limine_framebuffer *framebuffer;
extern uint32_t *framebuffer_addr;
extern uint32_t screen_width;
extern uint32_t screen_height;
extern uint32_t pitch;
extern uint32_t stride;
extern uint32_t bpp;
extern uint32_t cursor_x;   /* pixel coordinates */
extern uint32_t cursor_y;

/* -------- lifecycle -------- */
void screen_init(void);

/* -------- legacy single-glyph API (kept for compatibility) -------- */
void screen_putc(char c, uint32_t x, uint32_t y, uint32_t color);
void screen_write(const char *str, uint32_t x, uint32_t y, uint32_t color);
void screen_clear(uint32_t color);
void screen_scroll(uint32_t scroll_px, uint32_t color);

/* -------- terminal cell API (used by tty.c) -------- */

/* Put a printable character at the cursor and advance. Handles cursor
 * erase/redraw internally. */
void screen_putchar(char c);

/* Handle a control character: \n, \r, \b, \t, \f (form feed = clear). */
void screen_handle_control(char c);

/* Move the cursor by `n` cells in the given ANSI direction:
 * 'A' up, 'B' down, 'C' right, 'D' left. */
void screen_cursor_move(int direction, int n);

/* Position the cursor at 1-based (row, col). */
void screen_cursor_position(int row, int col);

/* Clear from the cursor to the end of the current line. */
void screen_clear_eol_at_cursor(void);

/* -------- cursor drawing + blinking -------- */
void screen_draw_cursor(void);
void screen_erase_cursor(void);
void screen_blink_tick(void);

/* -------- colour management -------- */
void     screen_set_fg_color(uint32_t color);
void     screen_reset_fg_color(void);
uint32_t screen_get_fg_color(void);

/* Legacy newline helper. */
void print_newline(void);

#endif /* SCREEN_H */
