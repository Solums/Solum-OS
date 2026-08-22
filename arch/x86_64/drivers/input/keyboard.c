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

#include <stdint.h>
#include "drivers/input/keyboard.h"
#include "drivers/port/port.h"
#include "drivers/tty.h"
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

/* Modifier state. */
static bool shift_held  = false;
static bool ctrl_held   = false;
static bool caps_lock   = false;

/* Scan Code Set 1 -> ASCII (unshifted). Index = make code. */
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

/* Push a decoded character into the TTY input ring. */
static void push_char(char c) {
    tty_input_push(c);
}

/* Push a multi-character ANSI escape sequence into the input ring. */
static void push_escape(const char *seq) {
    while (*seq) {
        tty_input_push(*seq++);
    }
}

/* -------- scan code decoding -------- */

static void handle_extended_key(uint8_t make_code, bool released) {
    if (released) return;  /* ignore releases for extended keys */

    switch (make_code) {
        case 0x48:  /* Up arrow */
            push_escape("\x1B[A");
            break;
        case 0x50:  /* Down arrow */
            push_escape("\x1B[B");
            break;
        case 0x4D:  /* Right arrow */
            push_escape("\x1B[C");
            break;
        case 0x4B:  /* Left arrow */
            push_escape("\x1B[D");
            break;
        case 0x47:  /* Home */
            push_escape("\x1B[H");
            break;
        case 0x4F:  /* End */
            push_escape("\x1B[F");
            break;
        case 0x53:  /* Delete */
            push_escape("\x1B[3~");
            break;
        case 0x49:  /* PageUp */
            push_escape("\x1B[5~");
            break;
        case 0x51:  /* PageDown */
            push_escape("\x1B[6~");
            break;
        default:
            /* Other extended keys (e.g. numpad arrows) — ignore. */
            break;
    }
}

static void handle_scancode(uint8_t code) {
    /* Extended key prefix — handle the next code as extended. */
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
    if (make_code == 0x1D) {
        /* Left Ctrl / Right Ctrl (extended 0xE0 0x1D is Right Ctrl) */
        ctrl_held = !released;
        extended = false;
        return;
    }
    if (make_code == 0x3A && !released) {
        /* CapsLock toggle on make (not repeat). */
        caps_lock = !caps_lock;
        extended = false;
        return;
    }

    /* Handle extended keys (arrows, Home, End, Delete, etc.). */
    if (extended) {
        handle_extended_key(make_code, released);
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
    if (make_code < 128) {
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

    /* Handle Ctrl+key combinations. */
    if (ctrl_held && c) {
        if (c >= 'a' && c <= 'z') {
            /* Ctrl+a = 0x01, Ctrl+b = 0x02, ..., Ctrl+z = 0x1A */
            c = c - 'a' + 1;
        } else if (c >= 'A' && c <= 'Z') {
            c = c - 'A' + 1;
        } else if (c == ' ') {
            c = 0x00;  /* Ctrl+Space = NUL */
        } else if (c == 0x0D) {
            /* Ctrl+Enter — pass through as-is. */
        } else if (c == 0x08) {
            /* Ctrl+Backspace — pass through. */
        } else {
            /* Other Ctrl+key combos: only pass through if the result
             * is a control character (0x01-0x1F). */
            if (c < 0x20 || c > 0x7E) {
                c = 0;  /* don't push */
            }
        }
    }

    if (c) {
        push_char(c);
    }

    extended = false;
}

/* -------- public API -------- */

int keyboard_irq_handler(void *ctx) {
    (void)ctx;
    uint8_t code = inb(KBD_DATA);
    handle_scancode(code);
    return IRQ_HANDLED;
}

/* Wait until i8042 input buffer is empty (controller ready to accept). */
static void kbd_wait_write(void) {
    int timeout = 100000;
    while ((inb(KBD_STATUS) & KBD_STAT_IN_BUF) && --timeout) {}
}

/* Wait until i8042 output buffer has data (response available). */
static void kbd_wait_read(void) {
    int timeout = 100000;
    while (!(inb(KBD_STATUS) & KBD_STAT_OUT_BUF) && --timeout) {}
}

/* Flush any pending data from the output buffer. */
static void kbd_flush(void) {
    while (inb(KBD_STATUS) & KBD_STAT_OUT_BUF) {
        inb(KBD_DATA);
    }
}

void keyboard_init(void) {
    /* Disable both ports and flush. */
    kbd_wait_write(); outb(KBD_CMD, 0xAD);  /* disable first port */
    kbd_wait_write(); outb(KBD_CMD, 0xA7);  /* disable second port */
    kbd_flush();

    /* Read controller config. */
    kbd_wait_write(); outb(KBD_CMD, 0x20);
    kbd_wait_read();
    uint8_t config = inb(KBD_DATA);

    /* Set bit 0 (keyboard IRQ enable), clear bit 1 (mouse IRQ),
     * set bit 2 (system flag). Don't touch bits 3,6,7. */
    config |= 0x01;
    config &= ~0x02;
    config |= 0x04;

    /* Write config: command 0x60 to port 0x64, then data to 0x60.
     * Must flush between command and data to avoid corruption. */
    kbd_wait_write(); outb(KBD_CMD, 0x60);
    kbd_flush();                       /* clear any stray data */
    kbd_wait_write(); outb(KBD_DATA, config);

    /* Re-enable first port. */
    kbd_wait_write(); outb(KBD_CMD, 0xAE);

    /* Reset keyboard and enable scanning. */
    kbd_wait_write(); outb(KBD_DATA, 0xFF);  /* reset */
    kbd_wait_read(); inb(KBD_DATA);          /* ACK */
    kbd_wait_read(); inb(KBD_DATA);          /* 0xAA = self-test passed */

    kbd_wait_write(); outb(KBD_DATA, 0xF4);  /* enable scanning */
    kbd_wait_read(); inb(KBD_DATA);          /* ACK */

    /* Register the IRQ1 handler. */
    interrupt_register(33, keyboard_irq_handler, NULL);

    logk(KERN_INFO "KBD: PS/2 keyboard initialised\n");
}

bool keyboard_has_data(void) {
    return tty_input_has_data();
}

size_t keyboard_read(char *buf, size_t count) {
    return tty_input_read(buf, count);
}
