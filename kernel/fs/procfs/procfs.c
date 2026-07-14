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
 * procfs — dynamic process information filesystem.
 *
 * Mounted at /System/Process. Layout:
 *
 *   /System/Process/
 *     version       — kernel version
 *     meminfo        — memory usage
 *     uptime         — scheduler ticks
 *     cpuinfo        — CPU info
 *     hostname       — system hostname
 *     0/             — per-PID directory (idle)
 *       status       — pid, name, state, cwd
 *     1/             — per-PID directory (shell)
 *       status
 *     ...
 *
 * Per-PID directories and their files are generated dynamically during
 * lookup and readdir — they do not exist as static vnodes. The lookup
 * function checks if a name is a numeric PID, and if so creates a
 * directory vnode with a "status" child on the fly.
 */

#include <stdint.h>
#include "kernel/fs/procfs.h"
#include "kernel/fs/vfs.h"
#include "kernel/mm/kmalloc.h"
#include "kernel/mm/pmm.h"
#include "kernel/proc/proc.h"
#include "solum.h"
#include "libc/string.h"
#include "kernel/msg/logk.h"

/* -------- helpers -------- */

static void uitoa_buf(uint64_t v, char *buf, int *len) {
    char tmp[24];
    int n = 0;
    if (v == 0) { tmp[n++] = '0'; }
    while (v > 0) { tmp[n++] = '0' + (v % 10); v /= 10; }
    for (int i = 0; i < n; i++) buf[i] = tmp[n - 1 - i];
    *len = n;
}

static int uitoa(uint64_t v, char *buf) {
    int len;
    uitoa_buf(v, buf, &len);
    buf[len] = '\0';
    return len;
}

static int parse_pid(const char *name) {
    if (!name || !*name) return -1;
    int pid = 0;
    const char *p = name;
    while (*p >= '0' && *p <= '9') {
        pid = pid * 10 + (*p - '0');
        p++;
    }
    if (*p != '\0') return -1;
    return pid;
}

/* -------- dynamic content generation -------- */

/* Generate content for a static top-level file. Returns 0 on success. */
static int gen_static_file(const char *name, char *buf, size_t bufsz, size_t *out_len) {
    size_t pos = 0;
    if (strcmp(name, "version") == 0) {
        memcpy(buf + pos, "Solum OS ", 9); pos += 9;
        memcpy(buf + pos, BASE_VERSION, strlen(BASE_VERSION)); pos += strlen(BASE_VERSION);
        buf[pos++] = '\n';
        memcpy(buf + pos, "build ", 6); pos += 6;
        memcpy(buf + pos, BUILD_DATE, strlen(BUILD_DATE)); pos += strlen(BUILD_DATE);
        buf[pos++] = '\n';
    } else if (strcmp(name, "meminfo") == 0) {
        struct pmm_stats ps = pmm_stats();
        const char *k1 = "TotalPages: ";
        memcpy(buf + pos, k1, strlen(k1)); pos += strlen(k1);
        pos += uitoa(ps.total_pages, buf + pos);
        buf[pos++] = '\n';
        const char *k2 = "FreePages: ";
        memcpy(buf + pos, k2, strlen(k2)); pos += strlen(k2);
        pos += uitoa(ps.free_pages, buf + pos);
        buf[pos++] = '\n';
        const char *k3 = "UsedPages: ";
        memcpy(buf + pos, k3, strlen(k3)); pos += strlen(k3);
        pos += uitoa(ps.used_pages, buf + pos);
        buf[pos++] = '\n';
    } else if (strcmp(name, "uptime") == 0) {
        extern uint64_t scheduler_ticks;
        pos += uitoa(scheduler_ticks, buf + pos);
        buf[pos++] = '\n';
    } else if (strcmp(name, "cpuinfo") == 0) {
        /* Build cpuinfo dynamically from the running architecture. */
        const char *arch;
#if defined(__x86_64__)
        arch = "x86_64";
#elif defined(__aarch64__)
        arch = "aarch64";
#elif defined(__riscv) && __riscv_xlen == 64
        arch = "riscv64";
#else
        arch = "unknown";
#endif
        const char *pfx = "arch: ";
        memcpy(buf + pos, pfx, strlen(pfx)); pos += strlen(pfx);
        memcpy(buf + pos, arch, strlen(arch)); pos += strlen(arch);
        buf[pos++] = '\n';
        const char *vendor = "vendor: Solum OS\n";
        memcpy(buf + pos, vendor, strlen(vendor)); pos += strlen(vendor);
    } else if (strcmp(name, "hostname") == 0) {
        /* Read hostname from /System/Config/HostName (dynamic). */
        int hfd = vfs_open("/System/Config/HostName", O_RDONLY, 0);
        if (hfd >= 0) {
            ssize_t hn = vfs_read(hfd, buf + pos, bufsz - pos - 1);
            vfs_close(hfd);
            if (hn > 0) pos += (size_t)hn;
            else { buf[pos++] = '\n'; }
        } else {
            buf[pos++] = '\n';
        }
    } else {
        return -1;
    }
    buf[pos] = '\0';
    *out_len = pos;
    return 0;
}

/* Generate /proc/<pid>/status content. */
static int gen_pid_status(int pid, char *buf, size_t bufsz, size_t *out_len) {
    extern task_t *task_lookup(uint64_t pid);
    task_t *t = task_lookup((uint64_t)pid);
    if (!t) return -1;

    size_t pos = 0;
    const char *k;

    k = "Pid: "; memcpy(buf + pos, k, strlen(k)); pos += strlen(k);
    pos += uitoa(t->pid, buf + pos);
    buf[pos++] = '\n';

    k = "Name: "; memcpy(buf + pos, k, strlen(k)); pos += strlen(k);
    memcpy(buf + pos, t->name, strlen(t->name)); pos += strlen(t->name);
    buf[pos++] = '\n';

    k = "PPid: "; memcpy(buf + pos, k, strlen(k)); pos += strlen(k);
    pos += uitoa(t->parent ? t->parent->pid : 0, buf + pos);
    buf[pos++] = '\n';

    k = "State: "; memcpy(buf + pos, k, strlen(k)); pos += strlen(k);
    const char *state_str;
    switch (t->state) {
        case TASK_UNUSED:   state_str = "UNUSED"; break;
        case TASK_RUNNABLE: state_str = "RUNNABLE"; break;
        case TASK_RUNNING:  state_str = "RUNNING"; break;
        case TASK_BLOCKED:  state_str = "BLOCKED"; break;
        case TASK_ZOMBIE:   state_str = "ZOMBIE"; break;
        default:            state_str = "UNKNOWN"; break;
    }
    memcpy(buf + pos, state_str, strlen(state_str)); pos += strlen(state_str);
    buf[pos++] = '\n';

    k = "Cwd: "; memcpy(buf + pos, k, strlen(k)); pos += strlen(k);
    memcpy(buf + pos, t->cwd, strlen(t->cwd)); pos += strlen(t->cwd);
    buf[pos++] = '\n';

    buf[pos] = '\0';
    *out_len = pos;
    return 0;
}

/* -------- vnode ops for static files -------- */

static int procfs_static_lookup(struct vnode *v, const char *name, struct vnode **out) {
    /* Static files have no children. */
    (void)v; (void)name; (void)out;
    return -1;
}

static ssize_t procfs_static_read(struct file *f, void *buf, size_t count) {
    if (!f->vnode) return -1;
    char data[1024];
    size_t dlen;
    if (gen_static_file(f->vnode->name, data, sizeof(data), &dlen) != 0) return -1;

    if (f->offset < 0 || (size_t)f->offset >= dlen) return 0;
    size_t avail = dlen - (size_t)f->offset;
    if (count > avail) count = avail;
    memcpy(buf, data + f->offset, count);
    f->offset += (off_t)count;
    return (ssize_t)count;
}

static off_t procfs_static_lseek(struct file *f, off_t offset, int whence) {
    char data[1024];
    size_t dlen;
    if (gen_static_file(f->vnode->name, data, sizeof(data), &dlen) != 0) return -1;
    off_t new_off;
    switch (whence) {
        case SEEK_SET: new_off = offset; break;
        case SEEK_CUR: new_off = f->offset + offset; break;
        case SEEK_END: new_off = (off_t)dlen + offset; break;
        default: return -1;
    }
    if (new_off < 0) return -1;
    f->offset = new_off;
    return new_off;
}

static const struct vnode_ops procfs_static_ops = {
    .lookup = procfs_static_lookup,
    .read   = procfs_static_read,
    .lseek  = procfs_static_lseek,
};

/* -------- vnode ops for PID status files -------- */

struct pid_status_data {
    int pid;
};

static ssize_t procfs_pid_status_read(struct file *f, void *buf, size_t count) {
    if (!f->vnode || !f->vnode->fs_data) return -1;
    struct pid_status_data *pd = (struct pid_status_data *)f->vnode->fs_data;
    char data[1024];
    size_t dlen;
    if (gen_pid_status(pd->pid, data, sizeof(data), &dlen) != 0) return -1;

    if (f->offset < 0 || (size_t)f->offset >= dlen) return 0;
    size_t avail = dlen - (size_t)f->offset;
    if (count > avail) count = avail;
    memcpy(buf, data + f->offset, count);
    f->offset += (off_t)count;
    return (ssize_t)count;
}

static off_t procfs_pid_status_lseek(struct file *f, off_t offset, int whence) {
    if (!f->vnode || !f->vnode->fs_data) return -1;
    struct pid_status_data *pd = (struct pid_status_data *)f->vnode->fs_data;
    char data[1024];
    size_t dlen;
    if (gen_pid_status(pd->pid, data, sizeof(data), &dlen) != 0) return -1;
    off_t new_off;
    switch (whence) {
        case SEEK_SET: new_off = offset; break;
        case SEEK_CUR: new_off = f->offset + offset; break;
        case SEEK_END: new_off = (off_t)dlen + offset; break;
        default: return -1;
    }
    if (new_off < 0) return -1;
    f->offset = new_off;
    return new_off;
}

static const struct vnode_ops procfs_pid_status_ops = {
    .read  = procfs_pid_status_read,
    .lseek = procfs_pid_status_lseek,
};

/* -------- vnode ops for PID directories -------- */

static int procfs_pid_dir_lookup(struct vnode *v, const char *name, struct vnode **out) {
    if (strcmp(name, "status") != 0) return -1;
    /* Create the status vnode on the fly. */
    struct vnode *sv = (struct vnode *)kmalloc(sizeof(struct vnode));
    if (!sv) return -1;
    memset(sv, 0, sizeof(*sv));
    strcpy(sv->name, "status");
    sv->type = VFS_FT_FILE;
    sv->ops = &procfs_pid_status_ops;
    sv->refcount = 1;
    sv->parent = v;

    struct pid_status_data *pd = (struct pid_status_data *)kmalloc(sizeof(*pd));
    if (!pd) { kfree(sv); return -1; }
    /* Extract PID from the directory vnode name. */
    pd->pid = parse_pid(v->name);
    sv->fs_data = pd;

    *out = sv;
    return 0;
}

static int procfs_pid_dir_readdir(struct vnode *v, size_t index,
                                   char *name, size_t name_sz, uint8_t *type_out) {
    (void)v;
    if (index == 0) {
        strncpy(name, ".", name_sz - 1); name[name_sz - 1] = '\0';
        if (type_out) *type_out = VFS_FT_DIR;
        return 0;
    }
    if (index == 1) {
        strncpy(name, "..", name_sz - 1); name[name_sz - 1] = '\0';
        if (type_out) *type_out = VFS_FT_DIR;
        return 0;
    }
    if (index == 2) {
        strncpy(name, "status", name_sz - 1); name[name_sz - 1] = '\0';
        if (type_out) *type_out = VFS_FT_FILE;
        return 0;
    }
    return -1;
}

static const struct vnode_ops procfs_pid_dir_ops = {
    .lookup  = procfs_pid_dir_lookup,
    .readdir = procfs_pid_dir_readdir,
};

/* -------- vnode ops for root directory -------- */

static struct vnode *procfs_root_vnode = NULL;

static int procfs_root_lookup(struct vnode *v, const char *name, struct vnode **out) {
    if (v->type != VFS_FT_DIR) return -1;

    /* Check static files first. */
    for (struct vnode *c = v->first_child; c; c = c->next_sibling) {
        if (strcmp(c->name, name) == 0) {
            c->refcount++;
            *out = c;
            return 0;
        }
    }

    /* Handle "self" -- resolves to current task's PID directory. */
    if (strcmp(name, "self") == 0) {
        extern task_t *current_task;
        if (!current_task) return -1;
        char pidbuf[16];
        uitoa(current_task->pid, pidbuf);
        /* Recurse with the numeric PID. */
        return procfs_root_lookup(v, pidbuf, out);
    }

    /* Check if name is a numeric PID. */
    int pid = parse_pid(name);
    if (pid < 0) return -1;

    /* Verify this PID exists. */
    extern task_t *task_lookup(uint64_t pid);
    task_t *t = task_lookup((uint64_t)pid);
    if (!t) return -1;

    /* Create a PID directory vnode on the fly. */
    struct vnode *pv = (struct vnode *)kmalloc(sizeof(struct vnode));
    if (!pv) return -1;
    memset(pv, 0, sizeof(*pv));
    strncpy(pv->name, name, VFS_NAME_MAX);
    pv->type = VFS_FT_DIR;
    pv->ops = &procfs_pid_dir_ops;
    pv->refcount = 1;
    pv->parent = v;
    *out = pv;
    return 0;
}

static int procfs_root_readdir(struct vnode *v, size_t index,
                                char *name, size_t name_sz, uint8_t *type_out) {
    if (v->type != VFS_FT_DIR) return -1;

    if (index == 0) {
        strncpy(name, ".", name_sz - 1); name[name_sz - 1] = '\0';
        if (type_out) *type_out = VFS_FT_DIR;
        return 0;
    }
    if (index == 1) {
        strncpy(name, "..", name_sz - 1); name[name_sz - 1] = '\0';
        if (type_out) *type_out = VFS_FT_DIR;
        return 0;
    }

    /* "self" symlink comes first (index 2). */
    if (index == 2) {
        strncpy(name, "self", name_sz - 1); name[name_sz - 1] = '\0';
        if (type_out) *type_out = VFS_FT_DIR;
        return 0;
    }

    /* Count static children. */
    size_t static_count = 0;
    for (struct vnode *c = v->first_child; c; c = c->next_sibling) static_count++;

    size_t real_index = index - 3;  /* skip ".", "..", "self" */
    if (real_index < static_count) {
        /* Return a static file. */
        size_t i = 0;
        for (struct vnode *c = v->first_child; c; c = c->next_sibling, i++) {
            if (i == real_index) {
                strncpy(name, c->name, name_sz - 1); name[name_sz - 1] = '\0';
                if (type_out) *type_out = c->type;
                return 0;
            }
        }
    }

    /* After static files, enumerate active PIDs dynamically. */
    real_index -= static_count;
    if (real_index == (size_t)-1) return -1;  /* underflow guard */

    /* Walk the task table. */
    extern task_t task_table[];
    extern uint64_t next_pid;
    size_t pid_idx = 0;
    for (int i = 0; i < MAX_TASKS; i++) {
        if (task_table[i].state == TASK_UNUSED) continue;
        if (pid_idx == real_index) {
            uitoa((uint64_t)task_table[i].pid, name);
            if (type_out) *type_out = VFS_FT_DIR;
            return 0;
        }
        pid_idx++;
    }
    return -1;
}

static const struct vnode_ops procfs_root_ops = {
    .lookup  = procfs_root_lookup,
    .readdir = procfs_root_readdir,
};

/* -------- mount -------- */

static int procfs_mount(struct mount *m, void *opts) {
    (void)opts;
    struct vnode *root = (struct vnode *)kmalloc(sizeof(struct vnode));
    if (!root) return -1;
    memset(root, 0, sizeof(*root));
    strcpy(root->name, "/");
    root->type = VFS_FT_DIR;
    root->ops = &procfs_root_ops;
    root->refcount = 1;
    root->mount = m;
    procfs_root_vnode = root;
    m->root = root;

    /* Create static files as children. */
    const char *filenames[] = {"version", "meminfo", "uptime", "cpuinfo", "hostname", NULL};
    for (int i = 0; filenames[i]; i++) {
        struct vnode *f = (struct vnode *)kmalloc(sizeof(struct vnode));
        if (!f) continue;
        memset(f, 0, sizeof(*f));
        strncpy(f->name, filenames[i], VFS_NAME_MAX);
        f->type = VFS_FT_FILE;
        f->ops = &procfs_static_ops;
        f->refcount = 1;
        f->parent = root;
        f->next_sibling = root->first_child;
        root->first_child = f;
    }

    return 0;
}

static const struct fs_type procfs_type = {
    .name = "procfs",
    .mount = procfs_mount,
};

void procfs_init(void) {
    vfs_register_fs(&procfs_type);
}
