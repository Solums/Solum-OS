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
 * PS/2 keyboard driver implementation.
 *
 * Scan Code Set 1 make-code → ASCII table. We handle:
 *   - Letters a-z (with Shift and CapsLock)
 *   - Digits 0-9 (with Shift for symbols)
 *   - Common punctuation
 *   - Enter, Backspace, Space, Tab, Escape
 *   - Arrow keys (extended, 0xE0-prefixed) — not yet fully decoded
 *
 * Unsupported keys are silently dropped.
 */

#include <stdint.h>
#include "drivers/input/keyboard.h"
#include "drivers/port/port.h"
#include "kernel/interrupt/interrupt.h"
#include "kernel/msg/logk.h"
#include "libc/string.h"

/* i8042 ports. */
#define KBD_DATA    0x60
#define KBD_STATUS  0x64
#define KBD_CMD     0x64

/* Status register bits. */
#define KBD_STAT_OUT_BUF  0x01   /* output buffer full (data available) */
#define KBD_STAT_IN_BUF   0x02   /* input buffer full (controller busy) */

/* Ring buffer of decoded characters. */
static char    kbd_buf[KBD_BUF_SIZE];
static size_t  kbd_head = 0;   /* write position */
static size_t  kbd_tail = 0;   /* read position */
static volatile bool kbd_full = false;

/* Modifier state. */
static bool shift_held  = false;
static bool caps_lock   = false;

/* Scan Code Set 1 → ASCII (unshifted). Index = make code. */
static const char scancode_set1_lower[128] = {
    /* 00-07 */ 0,    0x1B, '1',  '2',  '3',  '4',  '5',  '6',
    /* 08-0F */ '7',  '8',  '9',  '0',  '-',  '=',  0x08, 0x09,
    /* 10-17 */ 'q',  'w',  'e',  'r',  't',  'y',  'u',  'i',
    /* 18-1F */ 'o',  'p',  '[',  ']',  0x0D, 0,    'a',  's',
    /* 20-27 */ 'd',  'f',  'g',  'h',  'j',  'k',  'l',  ';',
    /* 28-2F */ '\'', '`',  0,    '\\', 'z',  'x',  'c',  'v',
    /* 30-37 */ 'b',  'n',  'm',  ',',  '.',  '/',  0,    '*',
    /* 38-3F */ 0,    ' ',  0,    0,    0,    0,    0,    0,
    /* 40-47 */ 0,    0,    0,    0,    0,    0,    0,    '7',
    /* 48-4F */ '8',  '9',  '-',  '4',  '5',  '6',  '+',  '1',
    /* 50-57 */ '2',  '3',  '0',  '.',  0,    0,    0,    0,
    /* 58-5F */ 0,    0,    0,    0,    0,    0,    0,    0,
    /* 60-67 */ 0,    0,    0,    0,    0,    0,    0,    0,
    /* 68-6F */ 0,    0,    0,    0,    0,    0,    0,    0,
    /* 70-77 */ 0,    0,    0,    0,    0,    0,    0,    0,
    /* 78-7F */ 0,    0,    0,    0,    0,    0,    0,    0,
};

/* Shifted versions of printable keys. */
static const char scancode_set1_upper[128] = {
    /* 00-07 */ 0,    0x1B, '!',  '@',  '#',  '$',  '%',  '^',
    /* 08-0F */ '&',  '*',  '(',  ')',  '_',  '+',  0x08, 0x09,
    /* 10-17 */ 'Q',  'W',  'E',  'R',  'T',  'Y',  'U',  'I',
    /* 18-1F */ 'O',  'P',  '{',  '}',  0x0D, 0,    'A',  'S',
    /* 20-27 */ 'D',  'F',  'G',  'H',  'J',  'K',  'L',  ':',
    /* 28-2F */ '"',  '~',  0,    '|',  'Z',  'X',  'C',  'V',
    /* 30-37 */ 'B',  'N',  'M',  '<',  '>',  '?',  0,    '*',
    /* 38-3F */ 0,    ' ',  0,    0,    0,    0,    0,    0,
    /* 40-47 */ 0,    0,    0,    0,    0,    0,    0,    0,
    /* 48-4F */ 0,    0,    0,    0,    0,    0,    0,    0,
    /* 50-57 */ 0,    0,    0,    0,    0,    0,    0,    0,
    /* 58-5F */ 0,    0,    0,    0,    0,    0,    0,    0,
    /* 60-67 */ 0,    0,    0,    0,    0,    0,    0,    0,
    /* 68-6F */ 0,    0,    0,    0,    0,    0,    0,    0,
    /* 70-77 */ 0,    0,    0,    0,    0,    0,    0,    0,
    /* 78-7F */ 0,    0,    0,    0,    0,    0,    0,    0,
};

/* -------- ring buffer helpers -------- */

static void kbd_push(char c) {
    if (kbd_full) return;   /* drop if full */
    kbd_buf[kbd_head] = c;
    kbd_head = (kbd_head + 1) % KBD_BUF_SIZE;
    if (kbd_head == kbd_tail) kbd_full = true;
}

static char kbd_pop(void) {
    char c = kbd_buf[kbd_tail];
    kbd_tail = (kbd_tail + 1) % KBD_BUF_SIZE;
    kbd_full = false;
    return c;
}

/* -------- scan code decoding -------- */

static void handle_scancode(uint8_t code) {
    /* Extended key prefix — ignore the 0xE0, handle the next code. */
    static bool extended = false;
    if (code == 0xE0) {
        extended = true;
        return;
    }

    /* Bit 7 set = break code (key released). */
    bool released = (code & 0x80) != 0;
    uint8_t make_code = code & 0x7F;

    /* Track modifier keys. */
    if (make_code == 0x2A || make_code == 0x36) {
        /* Left Shift / Right Shift */
        shift_held = !released;
        extended = false;
        return;
    }
    if (make_code == 0x3A && !released) {
        /* CapsLock toggle on make (not repeat). */
        caps_lock = !caps_lock;
        extended = false;
        return;
    }

    /* Only process make codes (key presses), not releases. */
    if (released) {
        extended = false;
        return;
    }

    /* Look up the character. */
    char c = 0;
    if (!extended && make_code < 128) {
        if (shift_held) {
            c = scancode_set1_upper[make_code];
            /* For letters, CapsLock inverts Shift. */
            if (c >= 'A' && c <= 'Z' && caps_lock) {
                c = c - 'A' + 'a';
            }
        } else {
            c = scancode_set1_lower[make_code];
            /* CapsLock affects letters only. */
            if (c >= 'a' && c <= 'z' && caps_lock) {
                c = c - 'a' + 'A';
            }
        }
    }

    if (c) {
        kbd_push(c);
    }

    extended = false;
}

/* -------- public API -------- */

int keyboard_irq_handler(void *ctx) {
    (void)ctx;
    /* Read the scan code from the data port. */
    uint8_t code = inb(KBD_DATA);
    handle_scancode(code);
    return IRQ_HANDLED;
}

void keyboard_init(void) {
    /* Clear any pending data. */
    while (inb(KBD_STATUS) & KBD_STAT_OUT_BUF) {
        inb(KBD_DATA);
    }

    /* Enable keyboard scanning. */
    while (inb(KBD_STATUS) & KBD_STAT_IN_BUF) {}
    outb(KBD_DATA, 0xF4);  /* enable scanning */

    /* Register the IRQ1 handler (vector 33 after PIC remap). */
    interrupt_register(33, keyboard_irq_handler, NULL);

    logk(KERN_INFO "KBD: PS/2 keyboard initialised\n");
}

bool keyboard_has_data(void) {
    return kbd_full || (kbd_head != kbd_tail);
}

size_t keyboard_read(char *buf, size_t count) {
    size_t n = 0;
    while (n < count) {
        /* Spin-wait until a character is available.
         * SYSCALL clears IF (via FMASK), so we must re-enable
         * interrupts here — otherwise the keyboard IRQ never fires
         * and we block forever. */
        while (!keyboard_has_data()) {
            __asm__ volatile ("sti; hlt");
        }
        /* Disable interrupts while reading from the buffer to avoid
         * a race with the IRQ handler. */
        __asm__ volatile ("cli");
        buf[n++] = kbd_pop();
        __asm__ volatile ("sti");
    }
    /* Restore IF=0 to match the SYSCALL entry state. */
    __asm__ volatile ("cli");
    return n;
}
