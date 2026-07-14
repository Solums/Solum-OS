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
 * Solum OS Virtual File System (VFS) layer.
 *
 * The VFS provides a uniform open/read/write/close/ioctl API over
 * arbitrary filesystem backends. Each backend registers a
 * `struct fs_type` describing its name and mount routine. A mounted
 * filesystem produces a `struct vnode` tree (the dentry cache is
 * implicit in the vnode parent/child pointers).
 *
 * Per-process state is minimal: a single global file-descriptor table
 * (we are uniprocessor + single address space for now). When the
 * kernel grows real processes this becomes per-process.
 *
 * The VFS does NOT know about disks. Filesystems are responsible for
 * fetching their own backing storage (ramfs uses kmalloc, devfs talks
 * to device drivers, an eventual ISO9660 fs would read the limine
 * module that contains the ISO image).
 */

#ifndef VFS_H
#define VFS_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

/* -------- Limits -------- */

#define VFS_MAX_FDS        256     /* per-process file descriptors         */
#define VFS_MAX_MOUNTS     32      /* simultaneous mounts                  */
#define VFS_MAX_PATH     1024     /* absolute path buffer                 */
#define VFS_NAME_MAX      255     /* single path component length         */
#define VFS_MAX_OPEN_PER_VFS 64   /* per-mount open-file table size       */

/* -------- Open flags -------- */

#define O_RDONLY    0x0000
#define O_WRONLY    0x0001
#define O_RDWR      0x0002
#define O_ACCMODE   0x0003
#define O_CREAT     0x0100
#define O_TRUNC     0x0200
#define O_APPEND    0x0400
#define O_DIRECTORY 0x0800
#define O_EXCL      0x1000

/* -------- Seek whence -------- */

#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

/* -------- File types -------- */

#define VFS_FT_FILE      1
#define VFS_FT_DIR       2
#define VFS_FT_CHARDEV   3
#define VFS_FT_BLOCKDEV  4
#define VFS_FT_PIPE      5
#define VFS_FT_SYMLINK   6

/* -------- vnode: in-memory inode -------- */

struct vnode;
struct file;
struct mount;
struct fs_type;

/* Standard integer typedefs used by the VFS API. Placed here so the
 * vnode_ops field types below resolve correctly. */
typedef uint64_t mode_t;
typedef int64_t  ssize_t;
typedef int64_t  off_t;

struct vnode_ops {
    /* Look up `name` in directory `v`. Returns 0 on success,
     * -1 if not found. */
    int     (*lookup)(struct vnode *v, const char *name, struct vnode **out);

    /* Read `count` bytes from `f->offset` into `buf`. Returns bytes
     * read, 0 at EOF, -1 on error. */
    ssize_t (*read)  (struct file *f, void *buf, size_t count);

    /* Write `count` bytes from `buf` to `f->offset`. Returns bytes
     * written, -1 on error. */
    ssize_t (*write) (struct file *f, const void *buf, size_t count);

    /* Change the file offset. Returns the new offset, -1 on error. */
    off_t   (*lseek) (struct file *f, off_t offset, int whence);

    /* ioctl-style control. Returns 0 on success, -1 on error. */
    int     (*ioctl) (struct file *f, uint32_t cmd, void *arg);

    /* Create a regular file in directory `v`. Returns 0 / -1. */
    int     (*create)(struct vnode *v, const char *name, mode_t mode);

    /* Create a directory in directory `v`. Returns 0 / -1. */
    int     (*mkdir) (struct vnode *v, const char *name, mode_t mode);

    /* Remove a name from directory `v`. Returns 0 / -1. */
    int     (*unlink)(struct vnode *v, const char *name);

    /* Enumerate directory entries. `index` is 0-based; returns 0 and
     * fills `name`/`type` on success, -1 when past the last entry. */
    int     (*readdir)(struct vnode *v, size_t index,
                       char *name, size_t name_sz, uint8_t *type_out);

    /* Release the vnode (called when refcount drops to zero). */
    void    (*release)(struct vnode *v);
};

struct vnode {
    char                 name[VFS_NAME_MAX + 1];
    uint8_t              type;          /* VFS_FT_* */
    uint32_t             refcount;
    struct mount        *mount;
    struct vnode        *parent;
    struct vnode        *first_child;
    struct vnode        *next_sibling;
    const struct vnode_ops *ops;
    void                *fs_data;       /* filesystem-private state */
    uint64_t             size;          /* file size in bytes, if known */
};

/* -------- file: an open instance of a vnode -------- */

struct file {
    bool           used;
    struct vnode  *vnode;
    off_t          offset;
    int            flags;               /* O_* */
    void          *private;             /* driver-private state */
};

/* -------- mount + fs_type -------- */

struct mount {
    bool              used;
    char              path[VFS_MAX_PATH];   /* mount point path     */
    struct vnode     *root;                  /* root vnode of this fs */
    const struct fs_type *type;
};

struct fs_type {
    const char *name;
    /* Mount: produce a root vnode for the given mount. Returns 0 / -1. */
    int  (*mount)(struct mount *m, void *opts);
};

/* -------- Public API -------- */

void vfs_init(void);

/* Register a filesystem type so it can be referenced by name in
 * vfs_mount(). */
int  vfs_register_fs(const struct fs_type *type);

/* Mount `fs_name` at `mountpoint`. `opts` is fs-specific. */
int  vfs_mount(const char *mountpoint, const char *fs_name, void *opts);

/* Open `path` with `flags` (and `mode` if O_CREAT). Returns an fd
 * >= 0, or -1 on error. */
int  vfs_open(const char *path, int flags, mode_t mode);

/* Close an fd. */
int  vfs_close(int fd);

/* Read/write/seek/ioctl on an fd. */
ssize_t vfs_read (int fd, void *buf, size_t count);
ssize_t vfs_write(int fd, const void *buf, size_t count);
off_t   vfs_lseek(int fd, off_t offset, int whence);
int     vfs_ioctl(int fd, uint32_t cmd, void *arg);

/* Directory operations. */
int  vfs_mkdir (const char *path, mode_t mode);
int  vfs_unlink(const char *path);

/* Resolve a path to its vnode (incrementing the refcount). Returns
 * NULL if the path does not exist. Useful for driver code that needs
 * a vnode handle without opening an fd. */
struct vnode *vfs_resolve(const char *path);

/* Release a vnode reference obtained from vfs_resolve(). */
void vfs_release(struct vnode *v);

/* File-descriptor table inspection (for debugging). */
struct file *vfs_fd_get(int fd);

#endif /* VFS_H */
