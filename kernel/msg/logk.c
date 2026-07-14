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
 * Kernel logging subsystem.
 *
 * TTY: only level <= KERN_ERR (0-3) goes to console.
 * Log file: ALL levels go to /System/Log/kernel.log after logk_init().
 */

#include "kernel/msg/printk.h"
#include "kernel/msg/vsnprintk.h"
#include "drivers/tty.h"
#include "solum.h"
#include "kernel/msg/logk.h"
#include "kernel/fs/vfs.h"

#define LOG_TTY_LEVEL  3   /* KERN_ERR: only 0-3 go to console */

static int log_fd = -1;

static const char *level_tag(int level)
{
    switch (level) {
        case 0: return "[EMERG] ";
        case 1: return "[ALERT] ";
        case 2: return "[CRIT] ";
        case 3: return "[ERR] ";
        case 4: return "[WARN] ";
        case 5: return "[NOTICE] ";
        case 6: return "[INFO] ";
        case 7: return "[DEBUG] ";
        default: return "[INFO] ";
    }
}

void logk_init(void)
{
    /* Create /System/Log directory if it doesn't exist (it's also
     * created by vfs_init, but we call this defensively). */
    vfs_mkdir("/System/Log", 0755);

    /* Open (or create) the kernel log file. We use O_WRONLY|O_CREAT|O_TRUNC
     * so each boot starts with a fresh log — matching the behaviour of
     * most simple kernels. A persistent log would use O_APPEND instead. */
    int fd = vfs_open("/System/Log/kernel.log",
                      O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        log_fd = fd;
        logk(KERN_INFO "LOG: kernel log started at /System/Log/kernel.log\n");
    }
}

static int printk_with_level(int level, const char *format, va_list args)
{
    static char kbuf[4096];
    const char *tag = level_tag(level);

    size_t tlen = strlen(tag);
    if (tlen >= sizeof(kbuf)) return 0;

    for (size_t i = 0; i < tlen; i++) kbuf[i] = tag[i];

    int msg_len = vsnprintk(kbuf + tlen, sizeof(kbuf) - tlen, format, args);
    if (msg_len < 0) msg_len = 0;

    size_t total = tlen + (size_t)msg_len;

    /* Console output: only critical messages (level <= LOG_TTY_LEVEL). */
    if (level <= LOG_TTY_LEVEL) {
        tty_write(kbuf, total);
    }

    /* Log file: ALL messages, if the log file is open. */
    if (log_fd >= 0) {
        vfs_write(log_fd, kbuf, total);
    }

    return (int)total;
}

void logk(const char *format, ...)
{
    int level = 6;  /* default KERN_INFO */
    const char *p = format;

    if (*p == '<') {
        p++;
        int v = 0;
        bool got = false;
        while (*p >= '0' && *p <= '9') {
            got = true;
            v = v * 10 + (*p - '0');
            p++;
        }
        if (got && *p == '>') {
            level = v;
            p++;
            format = p;
        }
    }

    /* Always process the message: it may go to the log file even if
     * it's below the TTY threshold. The only reason to skip entirely
     * is if neither channel is active (no TTY filter match AND no log
     * file) — but we always call printk_with_level so it can decide. */
    va_list args;
    va_start(args, format);
    printk_with_level(level, format, args);
    va_end(args);
}
