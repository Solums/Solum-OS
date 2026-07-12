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
 * ramfs — in-memory filesystem.
 *
 * Every file body is a single kmalloc'd buffer that grows on write.
 * Directories keep a linked list of child vnodes (managed by the VFS
 * layer via first_child/next_sibling). The ramfs-private state for
 * a regular file is just the data buffer + its capacity.
 *
 * ramfs is the filesystem used for /, /etc, /tmp, etc. — anywhere we
 * need writable scratch space before any disk driver is up.
 */

#include <stdint.h>
#include "kernel/fs/ramfs.h"
#include "kernel/fs/vfs.h"
#include "kernel/mm/kmalloc.h"
#include "kernel/mm/pmm.h"
#include "libc/string.h"
#include "kernel/msg/printk.h"
#include "kernel/msg/logk.h"

struct ramfs_inode {
    uint8_t *data;       /* file body, or NULL for directories */
    size_t   size;       /* bytes used in `data` */
    size_t   capacity;   /* allocated bytes in `data`           */
};

/* -------- vnode ops -------- */

static int ramfs_lookup(struct vnode *v, const char *name, struct vnode **out) {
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

static ssize_t ramfs_read(struct file *f, void *buf, size_t count) {
    struct ramfs_inode *ino = (struct ramfs_inode *)f->vnode->fs_data;
    if (!ino || f->vnode->type != VFS_FT_FILE) return -1;

    if (f->offset < 0) return -1;
    if ((size_t)f->offset >= ino->size) return 0;  /* EOF */

    size_t avail = ino->size - (size_t)f->offset;
    if (count > avail) count = avail;
    memcpy(buf, ino->data + f->offset, count);
    f->offset += (off_t)count;
    return (ssize_t)count;
}

static ssize_t ramfs_write(struct file *f, const void *buf, size_t count) {
    struct ramfs_inode *ino = (struct ramfs_inode *)f->vnode->fs_data;
    if (!ino || f->vnode->type != VFS_FT_FILE) return -1;

    size_t end = (size_t)f->offset + count;
    if (end > ino->capacity) {
        /* Allocate in page-sized chunks to avoid kmalloc bucket
         * fragmentation. kmalloc's largest bucket is 8192; anything
         * bigger goes through direct page allocation which can fail
         * if the slab is exhausted. By rounding up to page size we
         * ensure the allocation always goes through the page allocator
         * which has plenty of 4K pages. */
        size_t new_cap = (end + PMM_PAGE_SIZE - 1) & ~(size_t)(PMM_PAGE_SIZE - 1);
        if (new_cap < 4096) new_cap = 4096;
        uint8_t *nd = (uint8_t *)kmalloc(new_cap);
        if (!nd) {
            /* Fall back: try exact size. */
            new_cap = end;
            nd = (uint8_t *)kmalloc(new_cap);
            if (!nd) return -1;
        }
        if (ino->data && ino->size) memcpy(nd, ino->data, ino->size);
        if (ino->data) kfree(ino->data);
        ino->data = nd;
        ino->capacity = new_cap;
    }

    memcpy(ino->data + f->offset, buf, count);
    f->offset += (off_t)count;
    if ((size_t)f->offset > ino->size) ino->size = (size_t)f->offset;
    f->vnode->size = ino->size;
    return (ssize_t)count;
}

static off_t ramfs_lseek(struct file *f, off_t offset, int whence) {
    struct ramfs_inode *ino = (struct ramfs_inode *)f->vnode->fs_data;
    if (!ino) return -1;
    off_t new_off;
    switch (whence) {
        case SEEK_SET: new_off = offset; break;
        case SEEK_CUR: new_off = f->offset + offset; break;
        case SEEK_END: new_off = (off_t)ino->size + offset; break;
        default: return -1;
    }
    if (new_off < 0) return -1;
    f->offset = new_off;
    return new_off;
}

static int ramfs_create(struct vnode *v, const char *name, mode_t mode) {
    (void)mode;
    if (v->type != VFS_FT_DIR) return -1;
    /* Check duplicate. */
    for (struct vnode *c = v->first_child; c; c = c->next_sibling) {
        if (strcmp(c->name, name) == 0) return -1;
    }
    struct vnode *nv = (struct vnode *)kmalloc(sizeof(struct vnode));
    if (!nv) return -1;
    memset(nv, 0, sizeof(*nv));
    strncpy(nv->name, name, VFS_NAME_MAX);
    nv->type = VFS_FT_FILE;
    nv->ops = v->ops;
    nv->refcount = 1;
    nv->parent = v;
    nv->next_sibling = v->first_child;
    v->first_child = nv;

    struct ramfs_inode *ino = (struct ramfs_inode *)kmalloc(sizeof(*ino));
    if (!ino) { kfree(nv); return -1; }
    memset(ino, 0, sizeof(*ino));
    nv->fs_data = ino;
    return 0;
}

static int ramfs_mkdir(struct vnode *v, const char *name, mode_t mode) {
    (void)mode;
    if (v->type != VFS_FT_DIR) return -1;
    for (struct vnode *c = v->first_child; c; c = c->next_sibling) {
        if (strcmp(c->name, name) == 0) return -1;
    }
    struct vnode *nv = (struct vnode *)kmalloc(sizeof(struct vnode));
    if (!nv) return -1;
    memset(nv, 0, sizeof(*nv));
    strncpy(nv->name, name, VFS_NAME_MAX);
    nv->type = VFS_FT_DIR;
    nv->ops = v->ops;
    nv->refcount = 1;
    nv->parent = v;
    nv->next_sibling = v->first_child;
    v->first_child = nv;

    /* Directories have no fs_data (their content is the child list). */
    return 0;
}

static int ramfs_unlink(struct vnode *v, const char *name) {
    if (v->type != VFS_FT_DIR) return -1;
    struct vnode *prev = NULL;
    for (struct vnode *c = v->first_child; c; c = c->next_sibling) {
        if (strcmp(c->name, name) == 0) {
            if (prev) prev->next_sibling = c->next_sibling;
            else      v->first_child     = c->next_sibling;
            if (c->fs_data) {
                struct ramfs_inode *ino = (struct ramfs_inode *)c->fs_data;
                if (ino->data) kfree(ino->data);
                kfree(ino);
            }
            kfree(c);
            return 0;
        }
        prev = c;
    }
    return -1;
}

static int ramfs_readdir(struct vnode *v, size_t index,
                         char *name, size_t name_sz, uint8_t *type_out) {
    if (v->type != VFS_FT_DIR) return -1;

    /* Index 0 = ".", index 1 = "..", index 2+ = children. */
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

    /* Real children start at index 2. */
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

static const struct vnode_ops ramfs_ops = {
    .lookup  = ramfs_lookup,
    .read    = ramfs_read,
    .write   = ramfs_write,
    .lseek   = ramfs_lseek,
    .create  = ramfs_create,
    .mkdir   = ramfs_mkdir,
    .unlink  = ramfs_unlink,
    .readdir = ramfs_readdir,
};

/* -------- mount -------- */

static int ramfs_mount(struct mount *m, void *opts) {
    (void)opts;
    struct vnode *root = (struct vnode *)kmalloc(sizeof(struct vnode));
    if (!root) return -1;
    memset(root, 0, sizeof(*root));
    strcpy(root->name, "/");
    root->type = VFS_FT_DIR;
    root->ops = &ramfs_ops;
    root->refcount = 1;
    root->mount = m;
    m->root = root;
    return 0;
}

static const struct fs_type ramfs_type = {
    .name = "ramfs",
    .mount = ramfs_mount,
};

void ramfs_init(void) {
    vfs_register_fs(&ramfs_type);
}
