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
 * Initramfs: cpio "newc" format parser.
 *
 * The cpio newc format is a sequence of entries, each consisting of:
 *
 *   struct cpio_newc_header {
 *       char c_magic[6];       // "070701"
 *       char c_ino[8];
 *       char c_mode[8];
 *       char c_uid[8];
 *       char c_gid[8];
 *       char c_nlink[8];
 *       char c_mtime[8];
 *       char c_filesize[8];
 *       char c_devmajor[8];
 *       char c_devminor[8];
 *       char c_rdevmajor[8];
 *       char c_rdevminor[8];
 *       char c_namesize[8];
 *       char c_check[8];
 *   };
 *   // name (namesize bytes, NUL-terminated, padded to 4-byte boundary)
 *   // file data (filesize bytes, padded to 4-byte boundary)
 *
 * The archive ends with an entry named "TRAILER!!!".
 *
 * All fields are ASCII hex (lowercase). We parse them into a flat list
 * of (name, data, size) entries and expose them as a VFS mount.
 */

#include <stdint.h>
#include "kernel/fs/initramfs.h"
#include "kernel/fs/vfs.h"
#include "kernel/mm/kmalloc.h"
#include "libc/string.h"
#include "kernel/msg/printk.h"
#include "kernel/msg/logk.h"

#define CPIO_MAGIC "070701"
#define CPIO_MAGIC_LEN 6
#define CPIO_HEADER_SIZE 110   /* 6 + 13*8 */
#define CPIO_TRAILER "TRAILER!!!"

struct initramfs_entry {
    char     name[VFS_NAME_MAX + 1];
    uint8_t *data;
    size_t   size;
    bool     is_dir;
};

#define INITRAMFS_MAX_ENTRIES 512
static struct initramfs_entry entries[INITRAMFS_MAX_ENTRIES];
static size_t entry_count = 0;

/* -------- hex parsing -------- */

static uint32_t parse_hex(const char *s, int len) {
    uint32_t v = 0;
    for (int i = 0; i < len; i++) {
        char c = s[i];
        uint32_t d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else break;
        v = (v << 4) | d;
    }
    return v;
}

static size_t align4(size_t v) {
    return (v + 3) & ~3u;
}

/* -------- vnode ops -------- */

struct initramfs_node {
    struct initramfs_entry *entry;
};

static int initramfs_lookup(struct vnode *v, const char *name, struct vnode **out) {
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

static ssize_t initramfs_read(struct file *f, void *buf, size_t count) {
    struct initramfs_node *n = (struct initramfs_node *)f->vnode->fs_data;
    if (!n || !n->entry) return -1;

    if (f->offset < 0) return -1;
    if ((size_t)f->offset >= n->entry->size) return 0;

    size_t avail = n->entry->size - (size_t)f->offset;
    if (count > avail) count = avail;
    memcpy(buf, n->entry->data + f->offset, count);
    f->offset += (off_t)count;
    return (ssize_t)count;
}

static off_t initramfs_lseek(struct file *f, off_t offset, int whence) {
    struct initramfs_node *n = (struct initramfs_node *)f->vnode->fs_data;
    if (!n) return -1;
    off_t new_off;
    switch (whence) {
        case SEEK_SET: new_off = offset; break;
        case SEEK_CUR: new_off = f->offset + offset; break;
        case SEEK_END: new_off = (off_t)n->entry->size + offset; break;
        default: return -1;
    }
    if (new_off < 0) return -1;
    f->offset = new_off;
    return new_off;
}

static const struct vnode_ops initramfs_ops = {
    .lookup = initramfs_lookup,
    .read   = initramfs_read,
    .lseek  = initramfs_lseek,
};

/* -------- mount -------- */

static int initramfs_mount_fn(struct mount *m, void *opts) {
    (void)opts;
    /* Build the vnode tree from the parsed entries. */
    struct vnode *root = (struct vnode *)kmalloc(sizeof(struct vnode));
    if (!root) return -1;
    memset(root, 0, sizeof(*root));
    strcpy(root->name, "/");
    root->type = VFS_FT_DIR;
    root->ops = &initramfs_ops;
    root->refcount = 1;
    root->mount = m;
    m->root = root;

    /* For each entry, create a vnode and link it to the root (flat
     * structure; no subdirectories for now). */
    for (size_t i = 0; i < entry_count; i++) {
        if (entries[i].is_dir) continue;
        if (entries[i].name[0] == '\0') continue;

        /* Strip leading "/" from the name if present. */
        const char *name = entries[i].name;
        if (name[0] == '/') name++;

        struct vnode *nv = (struct vnode *)kmalloc(sizeof(struct vnode));
        if (!nv) continue;
        memset(nv, 0, sizeof(*nv));
        strncpy(nv->name, name, VFS_NAME_MAX);
        nv->type = VFS_FT_FILE;
        nv->ops = &initramfs_ops;
        nv->refcount = 1;
        nv->parent = root;
        nv->next_sibling = root->first_child;
        root->first_child = nv;

        struct initramfs_node *node = (struct initramfs_node *)kmalloc(sizeof(*node));
        if (!node) { kfree(nv); continue; }
        node->entry = &entries[i];
        nv->fs_data = node;
        nv->size = entries[i].size;
    }

    return 0;
}

static const struct fs_type initramfs_type = {
    .name = "initramfs",
    .mount = initramfs_mount_fn,
};

/* -------- parse + mount -------- */

void initramfs_mount(const void *data, size_t size) {
    if (!data || size == 0) return;

    /* Register the fs type (idempotent — safe to call more than once). */
    static bool registered = false;
    if (!registered) {
        vfs_register_fs(&initramfs_type);
        registered = true;
    }

    entry_count = 0;
    const uint8_t *p = (const uint8_t *)data;
    const uint8_t *end = p + size;

    while (p + CPIO_HEADER_SIZE <= end && entry_count < INITRAMFS_MAX_ENTRIES) {
        /* Check magic. */
        if (memcmp(p, CPIO_MAGIC, CPIO_MAGIC_LEN) != 0) {
            logk(KERN_ERR "INITRAMFS: bad magic at offset %zu\n", (size_t)(p - (const uint8_t *)data));
            break;
        }

        /* Parse fields. */
        uint32_t filesize  = parse_hex((const char *)p + 54, 8);
        uint32_t namesize  = parse_hex((const char *)p + 94, 8);
        uint32_t mode      = parse_hex((const char *)p + 14, 8);

        /* Name starts after the 110-byte header. */
        const char *name = (const char *)(p + CPIO_HEADER_SIZE);

        /* Check for trailer. */
        if (strcmp(name, CPIO_TRAILER) == 0) break;

        /* Data starts after the header + name (padded to 4 bytes). */
        size_t name_padded = align4(namesize);
        const uint8_t *file_data = p + CPIO_HEADER_SIZE + name_padded;
        size_t data_padded = align4(filesize);

        /* Store the entry. */
        struct initramfs_entry *e = &entries[entry_count];
        size_t copy_len = namesize < VFS_NAME_MAX ? namesize : VFS_NAME_MAX;
        memcpy(e->name, name, copy_len);
        e->name[copy_len] = '\0';
        /* Strip trailing NUL from name. */
        if (copy_len > 0 && e->name[copy_len - 1] == '\0') e->name[copy_len - 1] = '\0';

        e->data = (uint8_t *)file_data;
        e->size = filesize;
        e->is_dir = (mode & 0040000) == 0040000;
        entry_count++;

        p = file_data + data_padded;
    }

    logk(KERN_INFO "INITRAMFS: parsed %u entries\n", (unsigned)entry_count);

    /* Copy initramfs entries into the VFS. Directories are created via
     * vfs_mkdir, files via vfs_open+vfs_write. The cpio paths are
     * relative (e.g. "System/Tool/sh"); we prepend "/" to make them
     * absolute. */
    for (size_t i = 0; i < entry_count; i++) {
        const char *name = entries[i].name;
        if (!name || !*name) continue;

        /* Build absolute path. */
        char path[VFS_MAX_PATH];
        if (name[0] == '/') {
            strncpy(path, name, sizeof(path) - 1);
            path[sizeof(path) - 1] = '\0';
        } else {
            path[0] = '/';
            strncpy(path + 1, name, sizeof(path) - 2);
            path[sizeof(path) - 1] = '\0';
        }

        if (entries[i].is_dir) {
            vfs_mkdir(path, 0755);
        } else {
            /* Create intermediate parent directories for nested paths
             * like "Library/include/sys/mman.h". */
            char parent[VFS_MAX_PATH];
            strncpy(parent, path, sizeof(parent) - 1);
            parent[sizeof(parent) - 1] = '\0';
            for (char *p = parent + 1; *p; p++) {
                if (*p == '/') {
                    *p = '\0';
                    vfs_mkdir(parent, 0755);
                    *p = '/';
                }
            }
            /* Also mkdir the immediate parent. */
            char *last_slash = NULL;
            for (char *p = parent; *p; p++) if (*p == '/') last_slash = p;
            if (last_slash) {
                *last_slash = '\0';
                vfs_mkdir(parent, 0755);
                *last_slash = '/';
            }

            int ffd = vfs_open(path, O_WRONLY | O_CREAT, 0755);
            if (ffd >= 0) {
                vfs_write(ffd, entries[i].data, entries[i].size);
                vfs_close(ffd);
            } else {
                logk(KERN_ERR "INITRAMFS: cannot create %s (fd=%d)\n", path, ffd);
            }
        }
    }
}
