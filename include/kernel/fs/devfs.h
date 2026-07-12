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

#ifndef DEVFS_H
#define DEVFS_H

#include <stddef.h>
#include <stdint.h>
#include "kernel/fs/vfs.h"   /* picks up ssize_t */

void devfs_init(void);

/* Register a character device under /dev. `name` is the leaf path
 * component (e.g. "ttyS0"). `read`/`write`/`ioctl` may be NULL. */
int devfs_register_chardev(const char *name,
                           ssize_t (*read) (void *buf, size_t count),
                           ssize_t (*write)(const void *buf, size_t count),
                           int     (*ioctl)(uint32_t cmd, void *arg));

#endif
