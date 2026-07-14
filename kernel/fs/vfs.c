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
 * VFS core implementation.
 *
 * The VFS owns three global tables:
 *
 *   1. fs_type_table     — registered filesystem backends (ramfs, devfs, ...)
 *   2. mount_table       — active mounts; each entry has a path + root vnode
 *   3. fd_table          — open file descriptors (per-process in future)
 *
 * Path resolution walks the mount table to find the longest matching
 * mount-point prefix, then descends the vnode tree from that mount's
 * root, calling each vnode's lookup() op as we go.
 *
 * The root mount "/" is always present; it is mounted with ramfs and
 * acts as the top of the tree.
 */

#include <stdint.h>
#include "kernel/fs/vfs.h"
#include "kernel/mm/kmalloc.h"
#include "kernel/msg/printk.h"
#include "kernel/msg/logk.h"
#include "libc/string.h"

/* -------- global tables -------- */

#define VFS_MAX_FS_TYPES 8
static const struct fs_type *fs_type_table[VFS_MAX_FS_TYPES];
static size_t fs_type_count = 0;

static struct mount mount_table[VFS_MAX_MOUNTS];

static struct file fd_table[VFS_MAX_FDS];

/* -------- forward decls -------- */

static struct vnode *vnode_alloc(const char *name, uint8_t type,
                                 const struct vnode_ops *ops);
static void vnode_link_child(struct vnode *parent, struct vnode *child);
static struct mount *find_deepest_mount(const char *path, const char **rel_out);
static struct vnode *resolve_rel(struct vnode *root, const char *rel);

/* -------- fs_type registration -------- */

int vfs_register_fs(const struct fs_type *type) {
    if (!type || !type->name) return -1;
    if (fs_type_count >= VFS_MAX_FS_TYPES) return -1;
    /* Don't double-register. */
    for (size_t i = 0; i < fs_type_count; i++) {
        if (strcmp(fs_type_table[i]->name, type->name) == 0) return -1;
    }
    fs_type_table[fs_type_count++] = type;
    return 0;
}

static const struct fs_type *fs_type_lookup(const char *name) {
    for (size_t i = 0; i < fs_type_count; i++) {
        if (strcmp(fs_type_table[i]->name, name) == 0) return fs_type_table[i];
    }
    return NULL;
}

/* -------- mount table -------- */

static struct mount *mount_alloc(void) {
    for (size_t i = 0; i < VFS_MAX_MOUNTS; i++) {
        if (!mount_table[i].used) {
            memset(&mount_table[i], 0, sizeof(mount_table[i]));
            mount_table[i].used = true;
            return &mount_table[i];
        }
    }
    return NULL;
}

static struct mount *mount_find(const char *path) {
    struct mount *best = NULL;
    size_t best_len = 0;
    for (size_t i = 0; i < VFS_MAX_MOUNTS; i++) {
        if (!mount_table[i].used) continue;
        size_t ml = strlen(mount_table[i].path);
        if (ml > best_len &&
            strncmp(path, mount_table[i].path, ml) == 0 &&
            (path[ml] == '/' || path[ml] == '\0')) {
            best = &mount_table[i];
            best_len = ml;
        }
    }
    return best;
}

int vfs_mount(const char *mountpoint, const char *fs_name, void *opts) {
    if (!mountpoint || !fs_name) return -1;
    if (mountpoint[0] != '/') {
        logk(KERN_ERR "VFS: mount point must be absolute: %s\n", mountpoint);
        return -1;
    }

    const struct fs_type *type = fs_type_lookup(fs_name);
    if (!type) {
        logk(KERN_ERR "VFS: unknown filesystem type '%s'\n", fs_name);
        return -1;
    }

    /* The parent of the mount point must already exist (except for
     * the root mount, which we allow to bootstrap). */
    bool is_root = (strcmp(mountpoint, "/") == 0);
    if (!is_root && !vfs_resolve(mountpoint)) {
        logk(KERN_ERR "VFS: mount point does not exist: %s\n", mountpoint);
        return -1;
    }

    struct mount *m = mount_alloc();
    if (!m) {
        logk(KERN_ERR "VFS: too many mounts\n");
        return -1;
    }
    strncpy(m->path, mountpoint, VFS_MAX_PATH - 1);
    m->type = type;

    if (type->mount(m, opts) != 0) {
        m->used = false;
        logk(KERN_ERR "VFS: %s mount failed at %s\n", fs_name, mountpoint);
        return -1;
    }
    logk(KERN_INFO "VFS: mounted %s at %s\n", fs_name, mountpoint);
    return 0;
}

/* -------- vnode lifecycle -------- */

static struct vnode *vnode_alloc(const char *name, uint8_t type,
                                 const struct vnode_ops *ops) {
    struct vnode *v = (struct vnode *)kmalloc(sizeof(struct vnode));
    if (!v) return NULL;
    memset(v, 0, sizeof(*v));
    strncpy(v->name, name ? name : "", VFS_NAME_MAX);
    v->type = type;
    v->ops = ops;
    v->refcount = 1;
    return v;
}

static void vnode_link_child(struct vnode *parent, struct vnode *child) {
    if (!parent || !child) return;
    child->parent = parent;
    child->next_sibling = parent->first_child;
    parent->first_child = child;
}

struct vnode *vfs_resolve(const char *path) {
    if (!path || path[0] != '/') return NULL;

    const char *rel = NULL;
    struct mount *m = find_deepest_mount(path, &rel);
    if (!m || !m->root) return NULL;

    /* Skip leading '/' in rel for tree descent. */
    while (rel && *rel == '/') rel++;

    struct vnode *cur = m->root;
    cur->refcount++;

    if (rel && *rel) {
        struct vnode *found = resolve_rel(cur, rel);
        cur->refcount--;
        if (!found) return NULL;
        return found;
    }
    return cur;
}

void vfs_release(struct vnode *v) {
    if (!v) return;
    if (v->refcount > 0) v->refcount--;
    if (v->refcount == 0) {
        /* Dispatch to the filesystem's release op so it can free
         * fs-private data (e.g. pipe_inode buffers). Then free the
         * vnode itself. We must NOT free vnodes that are still linked
         * into a directory tree (have a parent or children) — those
         * are owned by the fs and will be freed when the fs is
         * unmounted. */
        if (v->ops && v->ops->release) {
            v->ops->release(v);
        }
        /* Only free vnodes that are not part of a directory tree.
         * Dynamic vnodes (pipes, procfs per-PID dirs) have no parent
         * and no children, so they're safe to free. */
        if (v->parent == NULL && v->first_child == NULL) {
            kfree(v);
        }
    }
}

/* Walk `rel` (e.g. "etc/motd") from `root`, calling lookup() at each
 * step. Returns the final vnode (refcount incremented) or NULL. */
static struct vnode *resolve_rel(struct vnode *root, const char *rel) {
    struct vnode *cur = root;
    cur->refcount++;

    char buf[VFS_NAME_MAX + 1];
    const char *p = rel;

    while (*p && cur) {
        /* Extract one path component into buf. */
        size_t i = 0;
        while (*p && *p != '/' && i < VFS_NAME_MAX) {
            buf[i++] = *p++;
        }
        buf[i] = '\0';
        while (*p == '/') p++;

        if (i == 0) continue;
        if (strcmp(buf, ".") == 0) continue;
        if (strcmp(buf, "..") == 0) {
            if (cur->parent) {
                struct vnode *up = cur->parent;
                up->refcount++;
                cur->refcount--;
                cur = up;
            }
            continue;
        }

        if (!cur->ops || !cur->ops->lookup) {
            cur->refcount--;
            return NULL;
        }
        struct vnode *next = NULL;
        if (cur->ops->lookup(cur, buf, &next) != 0 || !next) {
            cur->refcount--;
            return NULL;
        }
        /* lookup() returns a vnode with refcount=1; transfer. */
        cur->refcount--;
        cur = next;
    }

    return cur;
}

/* Find the deepest mount whose path is a prefix of `path`. Write a
 * pointer to the remainder of `path` past the mount point into
 * `rel_out`. */
static struct mount *find_deepest_mount(const char *path, const char **rel_out) {
    struct mount *best = NULL;
    size_t best_len = 0;
    for (size_t i = 0; i < VFS_MAX_MOUNTS; i++) {
        if (!mount_table[i].used) continue;
        size_t ml = strlen(mount_table[i].path);
        if (ml == 0) continue;
        bool match = false;
        if (ml == 1 && mount_table[i].path[0] == '/') {
            match = true;
        } else if (strncmp(path, mount_table[i].path, ml) == 0 &&
                   (path[ml] == '/' || path[ml] == '\0')) {
            match = true;
        }
        if (match && ml > best_len) {
            best = &mount_table[i];
            best_len = ml;
            if (rel_out) *rel_out = path + ml;
        }
    }
    return best;
}

/* -------- fd table -------- */

static int fd_alloc(void) {
    for (int i = 0; i < VFS_MAX_FDS; i++) {
        if (!fd_table[i].used) {
            memset(&fd_table[i], 0, sizeof(fd_table[i]));
            fd_table[i].used = true;
            return i;
        }
    }
    return -1;
}

static void fd_free(int fd) {
    if (fd < 0 || fd >= VFS_MAX_FDS) return;
    fd_table[fd].used = false;
}

struct file *vfs_fd_get(int fd) {
    if (fd < 0 || fd >= VFS_MAX_FDS) return NULL;
    if (!fd_table[fd].used) return NULL;
    return &fd_table[fd];
}

/* -------- open / close / read / write / lseek / ioctl -------- */

int vfs_open(const char *path, int flags, mode_t mode) {
    if (!path) return -1;

    struct vnode *v = vfs_resolve(path);
    if (!v) {
        if (flags & O_CREAT) {
            /* Find the parent directory and ask it to create the file. */
            char parent[VFS_MAX_PATH];
            char name[VFS_NAME_MAX + 1];
            const char *slash = strrchr(path, '/');
            if (!slash) return -1;
            size_t plen = (size_t)(slash - path);
            if (plen == 0) {
                parent[0] = '/'; parent[1] = '\0';
            } else {
                memcpy(parent, path, plen);
                parent[plen] = '\0';
            }
            const char *nm = slash + 1;
            size_t nlen = strlen(nm);
            if (nlen == 0 || nlen > VFS_NAME_MAX) return -1;
            memcpy(name, nm, nlen + 1);

            struct vnode *pv = vfs_resolve(parent);
            if (!pv || !pv->ops || !pv->ops->create) {
                if (pv) vfs_release(pv);
                return -1;
            }
            if (pv->ops->create(pv, name, mode) != 0) {
                vfs_release(pv);
                return -1;
            }
            v = vfs_resolve(path);
            vfs_release(pv);
            if (!v) return -1;
        } else {
            return -1;
        }
    }

    int fd = fd_alloc();
    if (fd < 0) {
        vfs_release(v);
        return -1;
    }
    fd_table[fd].vnode  = v;
    fd_table[fd].flags  = flags;
    fd_table[fd].offset = (flags & O_APPEND) ? (off_t)v->size : 0;
    return fd;
}

int vfs_close(int fd) {
    struct file *f = vfs_fd_get(fd);
    if (!f) return -1;
    if (f->vnode) vfs_release(f->vnode);
    fd_free(fd);
    return 0;
}

ssize_t vfs_read(int fd, void *buf, size_t count) {
    struct file *f = vfs_fd_get(fd);
    if (!f || !f->vnode || !f->vnode->ops || !f->vnode->ops->read) return -1;
    if ((f->flags & O_ACCMODE) == O_WRONLY) return -1;
    return f->vnode->ops->read(f, buf, count);
}

ssize_t vfs_write(int fd, const void *buf, size_t count) {
    struct file *f = vfs_fd_get(fd);
    if (!f || !f->vnode || !f->vnode->ops || !f->vnode->ops->write) return -1;
    if ((f->flags & O_ACCMODE) == O_RDONLY) return -1;
    ssize_t n = f->vnode->ops->write(f, buf, count);
    if (n > 0 && (f->flags & O_APPEND)) {
        f->offset = (off_t)f->vnode->size;
    }
    return n;
}

off_t vfs_lseek(int fd, off_t offset, int whence) {
    struct file *f = vfs_fd_get(fd);
    if (!f || !f->vnode || !f->vnode->ops || !f->vnode->ops->lseek) return -1;
    return f->vnode->ops->lseek(f, offset, whence);
}

int vfs_ioctl(int fd, uint32_t cmd, void *arg) {
    struct file *f = vfs_fd_get(fd);
    if (!f || !f->vnode || !f->vnode->ops || !f->vnode->ops->ioctl) return -1;
    return f->vnode->ops->ioctl(f, cmd, arg);
}

int vfs_mkdir(const char *path, mode_t mode) {
    if (!path) return -1;
    char parent[VFS_MAX_PATH];
    char name[VFS_NAME_MAX + 1];
    const char *slash = strrchr(path, '/');
    if (!slash) return -1;
    size_t plen = (size_t)(slash - path);
    if (plen == 0) {
        parent[0] = '/'; parent[1] = '\0';
    } else {
        memcpy(parent, path, plen);
        parent[plen] = '\0';
    }
    const char *nm = slash + 1;
    size_t nlen = strlen(nm);
    if (nlen == 0 || nlen > VFS_NAME_MAX) return -1;
    memcpy(name, nm, nlen + 1);

    struct vnode *pv = vfs_resolve(parent);
    if (!pv || !pv->ops || !pv->ops->mkdir) {
        if (pv) vfs_release(pv);
        return -1;
    }
    int rc = pv->ops->mkdir(pv, name, mode);
    vfs_release(pv);
    return rc;
}

int vfs_unlink(const char *path) {
    if (!path) return -1;
    char parent[VFS_MAX_PATH];
    char name[VFS_NAME_MAX + 1];
    const char *slash = strrchr(path, '/');
    if (!slash) return -1;
    size_t plen = (size_t)(slash - path);
    if (plen == 0) {
        parent[0] = '/'; parent[1] = '\0';
    } else {
        memcpy(parent, path, plen);
        parent[plen] = '\0';
    }
    const char *nm = slash + 1;
    size_t nlen = strlen(nm);
    if (nlen == 0 || nlen > VFS_NAME_MAX) return -1;
    memcpy(name, nm, nlen + 1);

    struct vnode *pv = vfs_resolve(parent);
    if (!pv || !pv->ops || !pv->ops->unlink) {
        if (pv) vfs_release(pv);
        return -1;
    }
    int rc = pv->ops->unlink(pv, name);
    vfs_release(pv);
    return rc;
}

/* -------- init -------- */

/* Forward decls for the built-in filesystems (ramfs, devfs). Their
 * init functions register the fs_type. */
void ramfs_init(void);
void devfs_init(void);

void vfs_init(void) {
    for (size_t i = 0; i < VFS_MAX_FDS; i++) fd_table[i].used = false;
    for (size_t i = 0; i < VFS_MAX_MOUNTS; i++) mount_table[i].used = false;

    ramfs_init();
    devfs_init();

    /* Mount the root ramfs. */
    if (vfs_mount("/", "ramfs", NULL) != 0) {
        logk(KERN_EMERG "VFS: failed to mount root ramfs\n");
        return;
    }

    /* Solum OS standard directory structure. */
    vfs_mkdir("/System", 0755);
    vfs_mkdir("/System/Boot", 0755);
    vfs_mkdir("/System/Config", 0755);
    vfs_mkdir("/System/Device", 0755);
    vfs_mkdir("/System/Process", 0755);
    vfs_mkdir("/System/Tool", 0755);
    vfs_mkdir("/System/Log", 0755);

    /* Create /System/Config/HostName with default value. */
    {
        int hfd = vfs_open("/System/Config/HostName", O_WRONLY | O_CREAT, 0644);
        if (hfd >= 0) {
            vfs_write(hfd, "SolumOS\n", 8);
            vfs_close(hfd);
        }
    }

    vfs_mkdir("/Library", 0755);
    vfs_mkdir("/Application", 0755);
    vfs_mkdir("/Temp", 0755);

    vfs_mkdir("/User", 0755);
    vfs_mkdir("/User/root", 0755);
    vfs_mkdir("/User/root/Documents", 0755);
    vfs_mkdir("/User/root/Downloads", 0755);
    vfs_mkdir("/User/root/Config", 0755);
    vfs_mkdir("/User/root/Programs", 0755);
    vfs_mkdir("/User/root/Temp", 0755);

    vfs_mkdir("/Volume", 0755);
    vfs_mkdir("/Volume/USB", 0755);
    vfs_mkdir("/Volume/Data", 0755);

    /* Mount devfs at /System/Device. */
    vfs_mount("/System/Device", "devfs", NULL);

    /* Mount procfs at /System/Process. */
    extern void procfs_init(void);
    procfs_init();
    vfs_mount("/System/Process", "procfs", NULL);

    logk(KERN_INFO "VFS: ready (%u fs types registered)\n", (unsigned)fs_type_count);
}
