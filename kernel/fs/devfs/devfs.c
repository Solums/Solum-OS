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
 * devfs — /dev tree backed by driver callbacks.
 *
 * Each entry stores three function pointers (read/write/ioctl) that
 * are invoked directly from the VFS layer. We do not buffer anything
 * here; callers are expected to handle their own buffering.
 *
 * Built-in nodes created on mount:
 *   /dev/null   — read returns 0, write discards
 *   /dev/zero   — read returns zeroes, write discards
 *   /dev/tty    — proxy to the active TTY device
 *   /dev/ttyS0  — serial console (when present)
 *   /dev/fb0    — framebuffer (when present)
 *
 * Drivers can register additional nodes via devfs_register_chardev().
 */

#include <stdint.h>
#include "kernel/fs/devfs.h"
#include "kernel/fs/vfs.h"
#include "kernel/mm/kmalloc.h"
#include "drivers/tty.h"
#include "drivers/port/serial.h"
#include "libc/string.h"
#include "kernel/msg/printk.h"

/* Private state for one device node. */
struct devfs_node {
    ssize_t (*read) (void *buf, size_t count);
    ssize_t (*write)(const void *buf, size_t count);
    int     (*ioctl)(uint32_t cmd, void *arg);
};

/* -------- vnode ops -------- */

static int devfs_lookup(struct vnode *v, const char *name, struct vnode **out) {
    if (v->type != VFS_FT_DIR) return -1;
    for (struct vnode *c = v->first_child; c; c = c->next_sibling) {
        if (strcmp(c->name, name) == 0) {
            c->refcount++;
            *out = c;
            return 0;
        }
    }
    return -1;
}

static ssize_t devfs_read(struct file *f, void *buf, size_t count) {
    struct devfs_node *d = (struct devfs_node *)f->vnode->fs_data;
    if (!d || !d->read) return -1;
    return d->read(buf, count);
    /* Note: we ignore f->offset — char devices are streams. */
}

static ssize_t devfs_write(struct file *f, const void *buf, size_t count) {
    struct devfs_node *d = (struct devfs_node *)f->vnode->fs_data;
    if (!d || !d->write) return -1;
    return d->write(buf, count);
}

static off_t devfs_lseek(struct file *f, off_t offset, int whence) {
    (void)offset; (void)whence;
    /* Char devices don't support seeking. Pretend success. */
    return f->offset;
}

static int devfs_ioctl(struct file *f, uint32_t cmd, void *arg) {
    struct devfs_node *d = (struct devfs_node *)f->vnode->fs_data;
    if (!d || !d->ioctl) return -1;
    return d->ioctl(cmd, arg);
}

static int devfs_readdir(struct vnode *v, size_t index,
                         char *name, size_t name_sz, uint8_t *type_out) {
    if (v->type != VFS_FT_DIR) return -1;

    if (index == 0) {
        strncpy(name, ".", name_sz - 1);
        name[name_sz - 1] = '\0';
        if (type_out) *type_out = VFS_FT_DIR;
        return 0;
    }
    if (index == 1) {
        strncpy(name, "..", name_sz - 1);
        name[name_sz - 1] = '\0';
        if (type_out) *type_out = VFS_FT_DIR;
        return 0;
    }

    size_t child_index = index - 2;
    size_t i = 0;
    for (struct vnode *c = v->first_child; c; c = c->next_sibling, i++) {
        if (i == child_index) {
            strncpy(name, c->name, name_sz - 1);
            name[name_sz - 1] = '\0';
            if (type_out) *type_out = c->type;
            return 0;
        }
    }
    return -1;
}

static const struct vnode_ops devfs_ops = {
    .lookup  = devfs_lookup,
    .read    = devfs_read,
    .write   = devfs_write,
    .lseek   = devfs_lseek,
    .ioctl   = devfs_ioctl,
    .readdir = devfs_readdir,
};

/* -------- builtin device callbacks -------- */

static ssize_t devnull_read(void *buf, size_t count) {
    (void)buf; (void)count;
    return 0;   /* always EOF */
}
static ssize_t devnull_write(const void *buf, size_t count) {
    (void)buf;
    return (ssize_t)count;   /* swallow everything */
}

static ssize_t devzero_read(void *buf, size_t count) {
    memset(buf, 0, count);
    return (ssize_t)count;
}
static ssize_t devzero_write(const void *buf, size_t count) {
    (void)buf;
    return (ssize_t)count;
}

/* /dev/tty proxies to the kernel TTY. On x86_64, reads pull from
 * the PS/2 keyboard driver. */
static ssize_t devtty_read(void *buf, size_t count) {
#ifdef __x86_64__
    extern size_t keyboard_read(char *buf, size_t count);
    if (count == 0) return 0;
    return (ssize_t)keyboard_read((char *)buf, count);
#else
    (void)buf; (void)count;
    return 0;
#endif
}
static ssize_t devtty_write(const void *buf, size_t count) {
    return (ssize_t)tty_write((const char *)buf, count);
}
static int devtty_ioctl(uint32_t cmd, void *arg) {
    (void)cmd; (void)arg;
    return 0;
}

/* /dev/ttyS0 — first serial port. */
static ssize_t devttyS0_read(void *buf, size_t count) {
    if (count == 0) return 0;
    char *p = (char *)buf;
    size_t n = 0;
    while (n < count) {
        /* Poll the serial port for incoming data. */
#ifdef __x86_64__
        /* Check if data is available: LSR bit 0 (Data Ready). */
        extern uint8_t inb(uint16_t port);
        uint8_t lsr = inb(SERIAL_COM1 + 5);
        if (!(lsr & 0x01)) break;  /* no data */
        p[n] = inb(SERIAL_COM1);
#else
        /* On non-x86, use the DTB-probed UART. */
        extern serial_port_t serial_default_port(void);
        serial_port_t port = serial_default_port();
        if (port == SERIAL_PORT_NONE) break;
        /* Read from UART data register. */
        /* TODO: proper UART RX on aarch64/riscv64 */
        break;
#endif
        n++;
    }
    return (ssize_t)n;
}
static ssize_t devttyS0_write(const void *buf, size_t count) {
#ifdef __x86_64__
    serial_port_t port = SERIAL_COM1;
#else
    serial_port_t port = serial_default_port();
#endif
    if (port == SERIAL_PORT_NONE) return -1;
    serial_write((const char *)buf, count, port);
    return (ssize_t)count;
}

/* -------- node registration -------- */

static struct vnode *devfs_root = NULL;

int devfs_register_chardev(const char *name,
                           ssize_t (*read) (void *buf, size_t count),
                           ssize_t (*write)(const void *buf, size_t count),
                           int     (*ioctl)(uint32_t cmd, void *arg)) {
    if (!devfs_root || !name) return -1;
    /* Duplicate name? */
    for (struct vnode *c = devfs_root->first_child; c; c = c->next_sibling) {
        if (strcmp(c->name, name) == 0) return -1;
    }
    struct vnode *nv = (struct vnode *)kmalloc(sizeof(struct vnode));
    if (!nv) return -1;
    memset(nv, 0, sizeof(*nv));
    strncpy(nv->name, name, VFS_NAME_MAX);
    nv->type = VFS_FT_CHARDEV;
    nv->ops = &devfs_ops;
    nv->refcount = 1;
    nv->parent = devfs_root;
    nv->next_sibling = devfs_root->first_child;
    devfs_root->first_child = nv;

    struct devfs_node *d = (struct devfs_node *)kmalloc(sizeof(*d));
    if (!d) { kfree(nv); return -1; }
    d->read = read;
    d->write = write;
    d->ioctl = ioctl;
    nv->fs_data = d;
    return 0;
}

/* -------- mount -------- */

static int devfs_mount(struct mount *m, void *opts) {
    (void)opts;
    struct vnode *root = (struct vnode *)kmalloc(sizeof(struct vnode));
    if (!root) return -1;
    memset(root, 0, sizeof(*root));
    strcpy(root->name, "/");
    root->type = VFS_FT_DIR;
    root->ops = &devfs_ops;
    root->refcount = 1;
    root->mount = m;
    devfs_root = root;
    m->root = root;

    /* Register built-in nodes. */
    devfs_register_chardev("null",  devnull_read,  devnull_write,  NULL);
    devfs_register_chardev("zero",  devzero_read,  devzero_write,  NULL);
    devfs_register_chardev("tty",   devtty_read,   devtty_write,   devtty_ioctl);
    /* Register virtual consoles tty0-tty3 (all proxy to the same
     * tty device, like Linux where tty0 is the active console). */
    devfs_register_chardev("tty0",  devtty_read,   devtty_write,   devtty_ioctl);
    devfs_register_chardev("tty1",  devtty_read,   devtty_write,   devtty_ioctl);
    devfs_register_chardev("tty2",  devtty_read,   devtty_write,   devtty_ioctl);
    devfs_register_chardev("tty3",  devtty_read,   devtty_write,   devtty_ioctl);
    /* Serial ports ttyS0-ttyS3. */
    devfs_register_chardev("ttyS0", devttyS0_read, devttyS0_write, NULL);
    devfs_register_chardev("ttyS1", devttyS0_read, devttyS0_write, NULL);
    devfs_register_chardev("ttyS2", devttyS0_read, devttyS0_write, NULL);
    devfs_register_chardev("ttyS3", devttyS0_read, devttyS0_write, NULL);
    return 0;
}

static const struct fs_type devfs_type = {
    .name = "devfs",
    .mount = devfs_mount,
};

void devfs_init(void) {
    vfs_register_fs(&devfs_type);
}
