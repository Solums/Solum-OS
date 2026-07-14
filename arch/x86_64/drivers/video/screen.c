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
 * Framebuffer console driver — industrial-grade terminal emulation.
 *
 * Design (modeled on Linux 1.0's fbcon + vt.c):
 *
 *   1. Cell grid: the screen is divided into a grid of fixed-size cells
 *      (CHAR_W x CHAR_H pixels). Each cell stores a character + colour
 *      attribute. This is the "screen buffer" — analogous to Linux's
 *      vc_screenbuf. All rendering reads from this grid, so cursor
 *      inversion and scrolling are trivial.
 *
 *   2. Inverse cursor: when the cursor is on, the cell under it is
 *      re-rendered with foreground/background swapped. The stored cell
 *      content is NOT modified — only the pixel output. When the cursor
 *      moves or blinks off, we re-render the original cell.
 *
 *   3. Blink: the timer IRQ calls screen_blink_tick() every tick. Every
 *      BLINK_PERIOD ticks the cursor toggles. Re-rendering only the
 *      affected cell keeps the cost negligible.
 *
 *   4. Scrolling: when the cursor advances past the bottom row, every
 *      row's cell data is shifted up by one, the bottom row is cleared,
 *      and the whole grid is re-rendered. This is O(rows*cols) but
 *      happens rarely.
 *
 *   5. ANSI SGR colours: the current foreground colour is tracked and
 *      stored per-cell, so re-renders preserve colours.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include "font.h"
#include "boot/limine.h"
#include "boot/li_req.h"
#include "arch.h"
#include "drivers/video/screen.h"

/* -------- global state (accessed by tty.c) -------- */

struct limine_framebuffer *framebuffer = NULL;
uint32_t *framebuffer_addr = NULL;
uint32_t screen_width = 0;
uint32_t screen_height = 0;
uint32_t pitch = 0;
uint32_t stride = 0;
uint32_t bpp = 0;
uint32_t cursor_x = 0;   /* pixel coordinates */
uint32_t cursor_y = 0;

/* -------- terminal cell grid -------- *
 *
 * Each cell stores a character code and an RGB foreground colour.
 * The background is always black (we don't track per-cell bg).
 */
#define MAX_COLS 256
#define MAX_ROWS 128

struct cell {
    char     ch;
    uint32_t fg;
};

static struct cell grid[MAX_ROWS][MAX_COLS];
static int n_cols = 0;   /* actual columns on this framebuffer */
static int n_rows = 0;   /* actual rows on this framebuffer */
static int cur_col = 0;  /* cursor column (cell index) */
static int cur_row = 0;  /* cursor row (cell index) */

/* Current foreground colour for text rendering. */
static uint32_t current_fg = VIDEO_WHITE;

/* Cursor blink state. */
#define BLINK_PERIOD  50   /* 50 ticks @ 100 Hz = 500 ms half-cycle */
static bool cursor_visible = true;
static bool cursor_drawn   = false;
static int  blink_counter  = 0;

/* Saved cell under the cursor (for inversion restore). */
static struct cell saved_cursor_cell;

/* -------- low-level pixel ops -------- */

static inline void put_pixel(uint32_t x, uint32_t y, uint32_t color) {
    if (!framebuffer_addr || stride == 0) return;
    if (x >= screen_width || y >= screen_height) return;
    framebuffer_addr[(uint64_t)y * (uint64_t)stride + (uint64_t)x] = color;
}

/* Render a single character glyph at pixel position (px, py) with the
 * given foreground and background colours. Non-pixel bits in the glyph
 * use `bg`; pixel bits use `fg`. */
static void render_glyph(char c, uint32_t px, uint32_t py,
                         uint32_t fg, uint32_t bg) {
    if (c < 32 || c >= 128) c = ' ';
    const uint8_t *glyph = vga_font[(uint8_t)c - 32];
    for (int row = 0; row < CHAR_HEIGHT; row++) {
        uint8_t byte = glyph[row];
        for (int col = 0; col < CHAR_WIDTH; col++) {
            uint32_t color = (byte & (1 << (7 - col))) ? fg : bg;
            put_pixel(px + col, py + row, color);
        }
    }
}

/* Render the cell at grid position (row, col) using its stored ch+fg.
 * If `invert` is true, fg and bg are swapped (for cursor display). */
static void render_cell(int row, int col, bool invert) {
    if (row < 0 || row >= n_rows || col < 0 || col >= n_cols) return;
    struct cell *ce = &grid[row][col];
    uint32_t px = SCREEN_MARGIN + col * CHAR_W;
    uint32_t py = SCREEN_MARGIN + row * CHAR_H;
    if (invert) {
        render_glyph(ce->ch, px, py, VIDEO_BLACK, ce->fg);
    } else {
        render_glyph(ce->ch, px, py, ce->fg, VIDEO_BLACK);
    }
}

/* -------- public API: character drawing -------- */

void screen_putc(char c, uint32_t x, uint32_t y, uint32_t color) {
    /* Legacy single-glyph draw (used nowhere internally now, but kept
     * for API compatibility). Renders directly to pixels without
     * touching the grid. */
    render_glyph(c, x, y, color, VIDEO_BLACK);
}

void screen_init() {
    if (framebuffer_request.response && framebuffer_request.response->framebuffer_count > 0) {
        framebuffer = framebuffer_request.response->framebuffers[0];
        framebuffer_addr = (uint32_t*)framebuffer->address;
        screen_width = framebuffer->width;
        screen_height = framebuffer->height;
        pitch = framebuffer->pitch;
        bpp = framebuffer->bpp;
        stride = framebuffer->pitch / sizeof(uint32_t);
    } else {
        halt();
    }
    /* Compute grid dimensions. */
    n_cols = (screen_width - 2 * SCREEN_MARGIN) / CHAR_W;
    n_rows = (screen_height - 2 * SCREEN_MARGIN) / CHAR_H;
    if (n_cols > MAX_COLS) n_cols = MAX_COLS;
    if (n_rows > MAX_ROWS) n_rows = MAX_ROWS;
    if (n_cols < 1) n_cols = 1;
    if (n_rows < 1) n_rows = 1;

    /* Initialise the grid to spaces. */
    for (int r = 0; r < n_rows; r++)
        for (int cc = 0; cc < n_cols; cc++) {
            grid[r][cc].ch = ' ';
            grid[r][cc].fg = VIDEO_WHITE;
        }

    screen_clear(VIDEO_BLACK);
    cur_col = 0;
    cur_row = 0;
    cursor_x = SCREEN_MARGIN;
    cursor_y = SCREEN_MARGIN;
    current_fg = VIDEO_WHITE;
    cursor_drawn = false;
    cursor_visible = true;
    blink_counter = 0;
}

void screen_write(const char *str, uint32_t x, uint32_t y, uint32_t color) {
    /* Legacy helper — draws a string at a pixel position. */
    uint32_t cx = x;
    while (*str) {
        screen_putc(*str, cx, y, color);
        cx += CHAR_W;
        str++;
    }
}

void screen_clear(uint32_t color) {
    if (!framebuffer_addr || stride == 0) return;
    for (uint32_t y = 0; y < screen_height; y++) {
        uint32_t *row = framebuffer_addr + y * stride;
        for (uint32_t x = 0; x < screen_width; x++) {
            row[x] = color;
        }
    }
    /* Reset the grid. */
    for (int r = 0; r < n_rows; r++)
        for (int cc = 0; cc < n_cols; cc++) {
            grid[r][cc].ch = ' ';
            grid[r][cc].fg = current_fg;
        }
    cursor_drawn = false;
}

/* Scroll the grid up by one row. The top row is lost; the bottom row
 * is cleared. Then re-render the whole screen. */
static void scroll_up(void) {
    /* Shift cell data. */
    for (int r = 0; r < n_rows - 1; r++) {
        for (int cc = 0; cc < n_cols; cc++) {
            grid[r][cc] = grid[r + 1][cc];
        }
    }
    /* Clear the bottom row. */
    for (int cc = 0; cc < n_cols; cc++) {
        grid[n_rows - 1][cc].ch = ' ';
        grid[n_rows - 1][cc].fg = current_fg;
    }
    /* Re-render everything. */
    for (int r = 0; r < n_rows; r++)
        for (int cc = 0; cc < n_cols; cc++)
            render_cell(r, cc, false);
}

/* Legacy scroll-by-pixels — kept for API compatibility but now unused
 * internally (we scroll by cell rows). */
void screen_scroll(uint32_t scroll_px, uint32_t color) {
    (void)scroll_px; (void)color;
    /* No-op: scrolling is handled via scroll_up() + cell grid. */
}

/* -------- cursor (cell-level, inverse) -------- */

/* Internal: draw the inverse cursor at (cur_row, cur_col). Saves the
 * cell's content first so erase can restore it. */
static void cursor_draw(void) {
    if (cur_row < 0 || cur_row >= n_rows) return;
    if (cur_col < 0 || cur_col >= n_cols) return;
    saved_cursor_cell = grid[cur_row][cur_col];
    render_cell(cur_row, cur_col, true);
    cursor_drawn = true;
}

/* Internal: erase the cursor by re-rendering the original cell. */
static void cursor_erase(void) {
    if (cur_row < 0 || cur_row >= n_rows) return;
    if (cur_col < 0 || cur_col >= n_cols) return;
    render_cell(cur_row, cur_col, false);
    cursor_drawn = false;
}

/* Public: erase cursor (called by tty.c before flush). */
void screen_erase_cursor() {
    if (!framebuffer_addr || stride == 0) return;
    if (cursor_drawn) cursor_erase();
}

/* Public: draw cursor (called by tty.c after flush). */
void screen_draw_cursor() {
    if (!framebuffer_addr || stride == 0) return;
    if (cursor_visible && !cursor_drawn) cursor_draw();
}

/* Called from the timer IRQ every tick. Toggles cursor visibility
 * every BLINK_PERIOD ticks. */
void screen_blink_tick(void) {
    if (!framebuffer_addr || stride == 0) return;
    blink_counter++;
    if (blink_counter >= BLINK_PERIOD) {
        blink_counter = 0;
        cursor_visible = !cursor_visible;
        if (cursor_visible && !cursor_drawn) {
            cursor_draw();
        } else if (!cursor_visible && cursor_drawn) {
            cursor_erase();
        }
    }
}

/* -------- cursor movement (called by tty.c) -------- *
 *
 * These update cur_col/cur_row and the pixel cursor_x/cursor_y.
 * The caller (tty_output_char_screen) is responsible for erasing the
 * old cursor before moving and drawing the new one after.
 */

/* Set the cursor cell position. Clamps to bounds. */
static void cursor_move_to(int col, int row) {
    if (col < 0) col = 0;
    if (col >= n_cols) col = n_cols - 1;
    if (row < 0) row = 0;
    if (row >= n_rows) row = n_rows - 1;
    cur_col = col;
    cur_row = row;
    cursor_x = SCREEN_MARGIN + col * CHAR_W;
    cursor_y = SCREEN_MARGIN + row * CHAR_H;
}

/* Advance the cursor one cell right; wrap to next line / scroll. */
static void cursor_advance(void) {
    cur_col++;
    if (cur_col >= n_cols) {
        cur_col = 0;
        cur_row++;
        if (cur_row >= n_rows) {
            scroll_up();
            cur_row = n_rows - 1;
        }
    }
    cursor_x = SCREEN_MARGIN + cur_col * CHAR_W;
    cursor_y = SCREEN_MARGIN + cur_row * CHAR_H;
}

/* Carriage return: cursor to column 0 of the current row. */
static void cursor_cr(void) {
    cur_col = 0;
    cursor_x = SCREEN_MARGIN;
}

/* Line feed: cursor down one row; scroll if needed.
 *
 * In ONLCR mode (the default for Linux consoles and the behaviour
 * every user-space program expects), a LF also performs a CR — i.e.
 * the cursor moves to column 0 of the next row. Without this, a bare
 * "\n" in the output stream would staircase each line one column to
 * the right of the previous one. */
static void cursor_lf(void) {
    cur_col = 0;
    cursor_x = SCREEN_MARGIN;
    cur_row++;
    if (cur_row >= n_rows) {
        scroll_up();
        cur_row = n_rows - 1;
    }
    cursor_y = SCREEN_MARGIN + cur_row * CHAR_H;
}

/* Backspace: move cursor left one cell, clear the cell. */
static void cursor_bs(void) {
    if (cur_col > 0) {
        cur_col--;
        cursor_x = SCREEN_MARGIN + cur_col * CHAR_W;
    }
    grid[cur_row][cur_col].ch = ' ';
    grid[cur_row][cur_col].fg = current_fg;
    render_cell(cur_row, cur_col, false);
}

/* Tab: advance to the next multiple of 4 columns. */
static void cursor_tab(void) {
    int next = (cur_col + 4) & ~3;
    if (next >= n_cols) {
        cur_col = 0;
        cursor_lf();
    } else {
        cur_col = next;
    }
    cursor_x = SCREEN_MARGIN + cur_col * CHAR_W;
}

/* Put a printable character at the cursor and advance. */
static void put_char_at_cursor(char c) {
    grid[cur_row][cur_col].ch = c;
    grid[cur_row][cur_col].fg = current_fg;
    render_cell(cur_row, cur_col, false);
    cursor_advance();
}

/* Clear from the current cursor position to the end of the line. */
static void clear_eol(void) {
    for (int cc = cur_col; cc < n_cols; cc++) {
        grid[cur_row][cc].ch = ' ';
        grid[cur_row][cc].fg = current_fg;
        render_cell(cur_row, cc, false);
    }
}

/* -------- public functions used by tty.c -------- */

void print_newline() {
    /* Legacy entry — used by old code paths. Equivalent to LF. */
    cursor_lf();
}

/* Erase the cursor, then put a character + advance, then redraw cursor.
 * This is the main entry point for tty_output_char_screen. */
void screen_putchar(char c) {
    if (cursor_drawn) cursor_erase();
    put_char_at_cursor(c);
    if (cursor_visible) cursor_draw();
}

/* Handle a control character (\n, \r, \b, \t, \f). */
void screen_handle_control(char c) {
    if (cursor_drawn) cursor_erase();
    switch (c) {
        case '\n': cursor_lf(); break;
        case '\r': cursor_cr(); break;
        case '\b': cursor_bs(); break;
        case '\t': cursor_tab(); break;
        case 0x0C: /* form feed = clear screen */
            screen_clear(VIDEO_BLACK);
            cursor_move_to(0, 0);
            break;
        default: break;
    }
    if (cursor_visible) cursor_draw();
}

/* Move the cursor by an ANSI sequence. */
void screen_cursor_move(int direction, int n) {
    if (cursor_drawn) cursor_erase();
    if (n < 1) n = 1;
    switch (direction) {
        case 'A': cursor_move_to(cur_col, cur_row - n); break;  /* up */
        case 'B': cursor_move_to(cur_col, cur_row + n); break;  /* down */
        case 'C': cursor_move_to(cur_col + n, cur_row); break;  /* right */
        case 'D': cursor_move_to(cur_col - n, cur_row); break;  /* left */
    }
    if (cursor_visible) cursor_draw();
}

/* Position the cursor at an absolute (1-based) row/column. */
void screen_cursor_position(int row, int col) {
    if (cursor_drawn) cursor_erase();
    cursor_move_to(col - 1, row - 1);
    if (cursor_visible) cursor_draw();
}

void screen_set_fg_color(uint32_t color) {
    current_fg = color;
}

void screen_reset_fg_color(void) {
    current_fg = VIDEO_WHITE;
}

uint32_t screen_get_fg_color(void) {
    return current_fg;
}

/* Clear from cursor to end of line (ANSI [K). Cursor stays in place. */
void screen_clear_eol_at_cursor(void) {
    if (cursor_drawn) cursor_erase();
    clear_eol();
    if (cursor_visible) cursor_draw();
}
