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
 * TTY subsystem.
 *
 * Design:
 *   - One ring buffer per console (we only have one console, but the
 *     ring is sized as a power of two so (head/tail) mod uses & instead
 *     of %, which compiles to a single AND instruction).
 *   - Outputs are dispatched to a list of "sinks": the framebuffer
 *     (x86_64 only) and any number of serial ports.
 *   - All output is serialised through one spinlock so concurrent
 *     printk() calls from interrupt handlers don't corrupt the ring.
 *   - A small set of ANSI helpers (tty_set_color / tty_reset_color)
 *     let printk consumers emit coloured output without knowing the
 *     escape sequences.
 *   - Input: a separate ring buffer (`tty_input_ring`) is fed by both
 *     the PS/2 keyboard driver and the serial port's IRQ handler.
 *     /dev/tty reads pull from this unified input ring.
 *
 * The console= kernel cmdline chooses which sinks are active. If no
 * console= is given, the kernel falls back to:
 *     x86_64:        tty0 + ttyS0
 *     aarch64/rv64:  the DT-probed UART
 */

#include "solum.h"
#include "boot/li_req.h"
#ifdef __x86_64__
#include "drivers/video/screen.h"
#endif
#include "drivers/port/serial.h"
#include "kernel/msg/logk.h"
#include "kernel/msg/printk.h"
#include "kernel/proc/proc.h"
#include "libc/string.h"
#include "arch.h"
#include "atomic.h"
#include "drivers/tty.h"

#define CONSOLE_DEVICE_MAX_LEN 16
#define CMDLINE_CONSOLE_PREFIX "console="
#define CMDLINE_CONSOLE_PREFIX_LEN 8

/* Must be a power of two. */
#define TTY_RING_MASK (TTY_BUFFER_SIZE - 1)

/* Input ring buffer (power of two). Fed by keyboard + serial IRQs. */
#define TTY_INPUT_SIZE 65536
#define TTY_INPUT_MASK (TTY_INPUT_SIZE - 1)

static volatile int tty_lock = 0;
static bool out_screen = false;
static bool out_serial[MAX_SERIAL_DEVS] = {0};

static serial_port_t serial_ports[MAX_SERIAL_DEVS] = {
#ifdef __x86_64__
    SERIAL_COM1, SERIAL_COM2, SERIAL_COM3, SERIAL_COM4
#else
    SERIAL_PORT_NONE, SERIAL_PORT_NONE, SERIAL_PORT_NONE, SERIAL_PORT_NONE
#endif
};

/* Power-of-two ring buffer for output. */
static struct {
    char  data[TTY_BUFFER_SIZE];
    size_t head;
    size_t tail;
    bool  flush_on_newline;
    bool  buffer_full;
} tty_ring = { .head = 0, .tail = 0, .flush_on_newline = true, .buffer_full = false };

/* Power-of-two ring buffer for input (keyboard + serial). */
static struct {
    char    data[TTY_INPUT_SIZE];
    size_t  head;
    size_t  tail;
    volatile bool full;
    volatile int  lock;
} tty_input_ring = { .head = 0, .tail = 0, .full = false, .lock = 0 };

/* -------- lock helpers -------- */

static inline void tty_lock_acquire(void) {
    while (atomic_exchange_int(&tty_lock, 1)) {
        pause();
    }
}

static inline void tty_lock_release(void) {
    atomic_store_release_int(&tty_lock, 0);
}

static inline void input_lock_acquire(void) {
    while (atomic_exchange_int(&tty_input_ring.lock, 1)) {
        pause();
    }
}

static inline void input_lock_release(void) {
    atomic_store_release_int(&tty_input_ring.lock, 0);
}

/* Forward decl: tty_buffer_putc() calls tty_flush_buffer() when the
 * ring fills or a newline is seen. */
static void tty_flush_buffer(void);

/* -------- screen sink (x86_64 framebuffer) -------- */

#ifdef __x86_64__
/* ANSI escape parser state for the framebuffer.
 *
 * State 0: normal text.
 * State 1: received ESC (0x1B), expecting '[' or other.
 * State 2: CSI — collecting parameter bytes until a final byte.
 *          Parameters are stored as semicolon-separated integers.
 */
static int ansi_state = 0;
static int ansi_params[16];     /* parsed SGR parameters */
static int ansi_param_count = 0;
static int ansi_current_param = 0;
static bool ansi_has_param = false;

/* Map an ANSI SGR colour code (30-37, 90-97) to an RGB value. */
static uint32_t ansi_color_to_rgb(int code) {
    switch (code) {
        case 30: case 90: return VIDEO_ANSI_BLACK;
        case 31: case 91: return VIDEO_ANSI_RED;
        case 32: case 92: return VIDEO_ANSI_GREEN;
        case 33: case 93: return VIDEO_ANSI_YELLOW;
        case 34: case 94: return VIDEO_ANSI_BLUE;
        case 35: case 95: return VIDEO_ANSI_MAGENTA;
        case 36: case 96: return VIDEO_ANSI_CYAN;
        case 37: case 97: return VIDEO_ANSI_WHITE;
        default:          return VIDEO_WHITE;
    }
}

/* Process a completed SGR (Select Graphic Rendition) sequence. */
static void ansi_process_sgr(void) {
    if (ansi_param_count == 0) {
        /* \x1b[m == \x1b[0m == reset. */
        screen_reset_fg_color();
        return;
    }
    for (int i = 0; i < ansi_param_count; i++) {
        int p = ansi_params[i];
        if (p == 0) {
            screen_reset_fg_color();
        } else if (p == 39) {
            screen_reset_fg_color();
        } else if (p >= 30 && p <= 37) {
            screen_set_fg_color(ansi_color_to_rgb(p));
        } else if (p >= 90 && p <= 97) {
            screen_set_fg_color(ansi_color_to_rgb(p));
        }
        /* Other codes (bold, underline, background, etc.) are ignored. */
    }
}

static void tty_output_char_screen(char c) {
    /* Handle ANSI escape sequences (ESC [ ... final byte). */
    if (ansi_state == 0 && c == 0x1B) {
        ansi_state = 1;
        return;
    }
    if (ansi_state == 1) {
        if (c == '[') { ansi_state = 2; ansi_param_count = 0; ansi_current_param = 0; ansi_has_param = false; return; }
        if (c == 'O') { ansi_state = 2; ansi_param_count = 0; ansi_current_param = 0; ansi_has_param = false; return; }
        ansi_state = 0;
        return;
    }
    if (ansi_state == 2) {
        /* CSI: collect parameters until a final byte (0x40..0x7E). */
        if (c >= '0' && c <= '9') {
            ansi_current_param = ansi_current_param * 10 + (c - '0');
            ansi_has_param = true;
            return;
        }
        if (c == ';') {
            if (ansi_param_count < 16) {
                ansi_params[ansi_param_count++] = ansi_has_param ? ansi_current_param : 0;
            }
            ansi_current_param = 0;
            ansi_has_param = false;
            return;
        }
        if (c >= 0x40 && c <= 0x7E) {
            /* Final byte. */
            if (ansi_has_param || ansi_param_count > 0) {
                if (ansi_param_count < 16) {
                    ansi_params[ansi_param_count++] = ansi_current_param;
                }
            }
            int param0 = (ansi_param_count > 0 && ansi_params[0] > 0) ? ansi_params[0] : 1;
            int param1 = (ansi_param_count > 1 && ansi_params[1] > 0) ? ansi_params[1] : 1;

            if (c == 'm') {
                ansi_process_sgr();
            } else if (c == 'J') {
                if (ansi_param_count > 0 && ansi_params[0] == 2) {
                    screen_clear(VIDEO_BLACK);
                }
            } else if (c == 'H' || c == 'f') {
                /* [<row>;<col>H -- 1-based. Note: ANSI uses row;col. */
                screen_cursor_position(param1, param0);
            } else if (c == 'K') {
                screen_clear_eol_at_cursor();
            } else if (c == 'A' || c == 'B' || c == 'C' || c == 'D') {
                screen_cursor_move(c, param0);
            }
            ansi_state = 0;
            ansi_param_count = 0;
            ansi_current_param = 0;
            ansi_has_param = false;
        }
        return;
    }

    /* Control characters. */
    if (c == '\n' || c == '\r' || c == '\b' || c == '\t' || c == 0x0C) {
        screen_handle_control(c);
        return;
    }
    if (c < 32 || c >= 127) {
        return;  /* silently drop other control chars */
    }
    screen_putchar(c);
}
#endif

/* -------- ring buffer (output) -------- */

static inline size_t ring_used(void) {
    if (tty_ring.buffer_full) return TTY_BUFFER_SIZE;
    return (tty_ring.head - tty_ring.tail) & TTY_RING_MASK;
}

static inline void ring_push(char c) {
    tty_ring.data[tty_ring.head] = c;
    tty_ring.head = (tty_ring.head + 1) & TTY_RING_MASK;
    if (tty_ring.head == tty_ring.tail) tty_ring.buffer_full = true;
}

static inline char ring_pop(void) {
    char c = tty_ring.data[tty_ring.tail];
    tty_ring.tail = (tty_ring.tail + 1) & TTY_RING_MASK;
    tty_ring.buffer_full = false;
    return c;
}

static void tty_buffer_putc(char c) {
    if (tty_ring.buffer_full) {
        tty_flush_buffer();
    }
    ring_push(c);
    if (tty_ring.flush_on_newline && c == '\n') {
        tty_flush_buffer();
    }
}

static void tty_buffer_puts(const char *s) {
    if (!s) return;
    while (*s) {
        tty_buffer_putc(*s++);
    }
}

static void tty_flush_buffer(void) {
    if (!tty_ring.buffer_full && tty_ring.head == tty_ring.tail) {
        return;
    }
#ifdef __x86_64__
    if (out_screen) screen_erase_cursor();
#endif
    size_t n = ring_used();
    for (size_t i = 0; i < n; i++) {
        char c = ring_pop();

        for (int s = 0; s < MAX_SERIAL_DEVS; s++) {
            if (out_serial[s] && serial_ports[s] != SERIAL_PORT_NONE) {
                serial_putc(c, serial_ports[s]);
            }
        }
#ifdef __x86_64__
        if (out_screen && c) {
            tty_output_char_screen(c);
        }
#endif
    }
#ifdef __x86_64__
    if (out_screen) screen_draw_cursor();
#endif
}

/* -------- input ring buffer -------- */

/* Wait queue for tasks blocked in tty_input_read. Multiple tasks can
 * wait simultaneously; tty_input_push wakes all of them. */
static struct waitq tty_input_wq = WAITQ_INIT;

/* Foreground task: the task that currently "owns" the terminal.
 * When a child is exec'd, the shell sets this to the child's PID so
 * that ^C (0x03) is delivered as SIGINT to the child, not passed
 * through as a raw byte. When no child is running, this is 0, meaning
 * the input goes to whoever reads (usually the shell). */
static uint64_t fg_pid = 0;

/* Set/get the foreground task PID. Called by sys_exec (set) and
 * task_exit (clear). */
void tty_set_foreground(uint64_t pid) { fg_pid = pid; }
uint64_t tty_get_foreground(void) { return fg_pid; }

/* Push a character into the unified input ring. Called from keyboard
 * and serial IRQ handlers. Wakes any task blocked in tty_input_read.
 *
 * Special handling: if ^C (0x03) arrives and a foreground task is
 * set, deliver SIGINT to that task instead of queuing the byte. This
 * lets the user interrupt a running child program (e.g. `cat` or
 * `tcc`) with ^C, even though the parent shell is blocked in
 * task_exec and not reading input. */
void tty_input_push(char c) {
    /* ^C → SIGINT to foreground task. */
    if (c == 0x03 && fg_pid != 0) {
        extern int task_kill(uint64_t pid, int sig);
        task_kill(fg_pid, SIGINT);
        return;  /* don't queue the ^C byte */
    }

    input_lock_acquire();
    if (!tty_input_ring.full) {
        tty_input_ring.data[tty_input_ring.head] = c;
        tty_input_ring.head = (tty_input_ring.head + 1) & TTY_INPUT_MASK;
        if (tty_input_ring.head == tty_input_ring.tail) tty_input_ring.full = true;
    }
    input_lock_release();

    /* Wake any tasks blocked in tty_input_read. */
    waitq_wake_all(&tty_input_wq);
}

/* Read up to `count` characters from the input ring. Blocks the current
 * task on the tty input wait queue until data is available. After each
 * wake-up, checks for pending signals (so SIGINT from ^C can terminate
 * a blocked reader). */
size_t tty_input_read(char *buf, size_t count) {
    size_t n = 0;
    while (n < count) {
        /* If no data is available, block on the wait queue. */
        if (tty_input_ring.head == tty_input_ring.tail && !tty_input_ring.full) {
            waitq_wait(&tty_input_wq);
            /* After waking, check for pending signals. If SIGINT (or
             * any fatal signal) is pending, task_check_signals will
             * call task_exit and never return. */
            task_check_signals();
            continue;
        }

        /* Data is available — pop one character. */
        input_lock_acquire();
        if (tty_input_ring.head == tty_input_ring.tail && !tty_input_ring.full) {
            input_lock_release();
            continue;  /* spurious wake, retry */
        }
        buf[n] = tty_input_ring.data[tty_input_ring.tail];
        tty_input_ring.tail = (tty_input_ring.tail + 1) & TTY_INPUT_MASK;
        tty_input_ring.full = false;
        input_lock_release();
        n++;
        if (count == 1) break;
    }
    return n;
}

/* Non-blocking: check if input data is available. */
bool tty_input_has_data(void) {
    return tty_input_ring.full || (tty_input_ring.head != tty_input_ring.tail);
}

/* -------- cmdline parsing -------- */

static void tty_parse_cmdline(const char *cmdline) {
#if !defined(__x86_64__)
    /* DT-driven architectures: probe the console UART up-front so
     * the fallback below has something to fall back to. */
    if (serial_ports[0] == SERIAL_PORT_NONE) {
        serial_ports[0] = serial_probe();
    }
#endif

    if (!cmdline) {
#if !defined(__x86_64__)
        if (serial_ports[0] != SERIAL_PORT_NONE) out_serial[0] = true;
#endif
        return;
    }

    size_t len = strlen(cmdline);
    const char *ptr = cmdline;

    while (ptr < cmdline + len) {
        const char *console_pos = strstr(ptr, CMDLINE_CONSOLE_PREFIX);
        if (!console_pos) break;

        ptr = console_pos + CMDLINE_CONSOLE_PREFIX_LEN;

        const char *param_end = ptr;
        while (*param_end && *param_end != ' ') param_end++;

        const char *device_start = ptr;
        while (device_start < param_end) {
            const char *comma = device_start;
            while (comma < param_end && *comma != ',') comma++;

            size_t device_len = comma - device_start;
            if (device_len > 0 && device_len < CONSOLE_DEVICE_MAX_LEN) {
                char device[CONSOLE_DEVICE_MAX_LEN];
                memcpy(device, device_start, device_len);
                device[device_len] = '\0';

                if (strcmp(device, "tty0") == 0) {
                    out_screen = true;
                } else if (strncmp(device, "ttyS", 4) == 0) {
                    const char *num_str = device + 4;
                    int port_num = 0;
                    while (*num_str >= '0' && *num_str <= '9') {
                        port_num = port_num * 10 + (*num_str - '0');
                        num_str++;
                    }
                    if (port_num >= 0 && port_num < MAX_SERIAL_DEVS &&
                        serial_ports[port_num] != SERIAL_PORT_NONE) {
                        out_serial[port_num] = true;
                    }
                }
            }
            device_start = comma + (*comma == ',' ? 1 : 0);
        }
        ptr = param_end;
    }

    /* Fallback if nothing was specified. */
#ifdef __x86_64__
    bool any = out_screen;
#else
    bool any = false;
#endif
    for (int i = 0; i < MAX_SERIAL_DEVS; i++) {
        if (out_serial[i]) { any = true; break; }
    }
    if (!any) {
#ifdef __x86_64__
        out_screen = true;
#endif
        if (serial_ports[0] != SERIAL_PORT_NONE) out_serial[0] = true;
    }
}

static void tty_init_devices(void) {
#ifdef __x86_64__
    if (out_screen) screen_init();
#endif
    for (int i = 0; i < MAX_SERIAL_DEVS; i++) {
        if (out_serial[i] && serial_ports[i] != SERIAL_PORT_NONE) {
            serial_init(serial_ports[i]);
            serial_putc('\n', serial_ports[i]);
        }
    }
}

static int tty_device_amount(void) {
    unsigned int j = 0;
    for (int i = 0; i < MAX_SERIAL_DEVS; i++) {
        if (out_serial[i] && serial_ports[i] != SERIAL_PORT_NONE) j++;
    }
    return out_screen ? (int)(1 + j) : (int)j;
}

void tty_init(void) {
    tty_parse_cmdline(get_cmdline());
    tty_init_devices();
    logk(KERN_INFO "TTY: Device initialized\n");
    logk(KERN_INFO "TTY: %d Devices enabled\n", tty_device_amount());
}

/* -------- public output API -------- */

int tty_putc(char c) {
    tty_lock_acquire();
    tty_buffer_putc(c);
    tty_lock_release();
    return 1;
}

int tty_write(const char *buf, size_t len) {
    if (!buf || len == 0) return 0;
    tty_lock_acquire();
    for (size_t i = 0; i < len; i++) tty_buffer_putc(buf[i]);
    tty_lock_release();
    return (int)len;
}

int tty_puts(const char *s) {
    if (!s) return 0;
    tty_lock_acquire();
    tty_buffer_puts(s);
    tty_lock_release();
    return (int)strlen(s);
}

void tty_flush(void) {
    tty_lock_acquire();
    tty_flush_buffer();
    tty_lock_release();
}

size_t tty_buffer_usage(void) {
    tty_lock_acquire();
    size_t usage = ring_used();
    tty_lock_release();
    return usage;
}

/* -------- ANSI color helpers -------- */

static const char *const ansi_colors[] = {
    "\x1b[30m", "\x1b[31m", "\x1b[32m", "\x1b[33m",
    "\x1b[34m", "\x1b[35m", "\x1b[36m", "\x1b[37m",
    "\x1b[90m", "\x1b[91m", "\x1b[92m", "\x1b[93m",
    "\x1b[94m", "\x1b[95m", "\x1b[96m", "\x1b[97m",
};

void tty_set_color(tty_color_t color) {
    if (color < 0 || color >= TTY_COLOR_COUNT) return;
    tty_puts(ansi_colors[color]);
}

void tty_reset_color(void) {
    tty_puts(ANSI_DEFA);
}
