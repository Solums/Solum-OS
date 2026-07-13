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
 * Generic syscall implementations.
 *
 * Each syscall handler takes the syscall_frame and returns an int64_t:
 *   >= 0: success (return value)
 *   <  0: error (currently just -1; proper errno codes can be added)
 */

#include <stdint.h>
#include "kernel/syscall/syscall.h"
#include "kernel/proc/proc.h"
#include "kernel/fs/vfs.h"
#include "drivers/tty.h"
#include "kernel/msg/printk.h"
#include "kernel/msg/logk.h"
#include "libc/string.h"

/* Forward decl from proc.c. */
extern task_t *current_task;

/* Debug: track the frame pointer received by syscall_dispatch. */
volatile uint64_t debug_frame_addr = 0;
volatile uint64_t debug_saved_r9 = 0;

/* -------- sys_write -------- */
static int64_t sys_write(int fd, const void *buf, size_t count) {
    if (!current_task || fd < 0 || fd >= TASK_MAX_FDS) return -1;
    struct task_fd *tfd = &current_task->fds[fd];
    if (!tfd->used || !tfd->vnode) return -1;
    if (!tfd->vnode->ops || !tfd->vnode->ops->write) return -1;
    /* Build a temporary struct file for the vnode op. */
    struct file f = { .vnode = tfd->vnode, .flags = tfd->flags, .offset = tfd->offset };
    ssize_t n = tfd->vnode->ops->write(&f, buf, count);
    if (n > 0) tfd->offset = f.offset;
    return n;
}

/* -------- sys_read -------- */
static int64_t sys_read(int fd, void *buf, size_t count) {
    if (!current_task || fd < 0 || fd >= TASK_MAX_FDS) return -1;
    struct task_fd *tfd = &current_task->fds[fd];
    if (!tfd->used || !tfd->vnode) return -1;
    if (!tfd->vnode->ops || !tfd->vnode->ops->read) return -1;
    struct file f = { .vnode = tfd->vnode, .flags = tfd->flags, .offset = tfd->offset };
    ssize_t n = tfd->vnode->ops->read(&f, buf, count);
    if (n > 0) tfd->offset = f.offset;
    return n;
}

/* -------- sys_exit -------- */
static int64_t sys_exit(int status) {
    task_exit(status);
    __builtin_unreachable();
}

/* -------- sys_getpid -------- */
static int64_t sys_getpid(void) {
    return current_task ? (int64_t)current_task->pid : 0;
}

/* -------- sys_yield -------- */
static int64_t sys_yield(void) {
    task_yield();
    return 0;
}

/* -------- sys_open -------- */
static int64_t sys_open(const char *path, int flags, uint32_t mode) {
    if (!current_task || !path) return -1;
    struct vnode *v = vfs_resolve(path);
    if (!v) {
        if (!(flags & O_CREAT)) return -1;
        /* Create the file via parent directory. */
        char parent[VFS_MAX_PATH];
        char name[VFS_NAME_MAX + 1];
        const char *slash = strrchr(path, '/');
        if (!slash) return -1;
        size_t plen = (size_t)(slash - path);
        if (plen == 0) { parent[0] = '/'; parent[1] = '\0'; }
        else { memcpy(parent, path, plen); parent[plen] = '\0'; }
        const char *nm = slash + 1;
        size_t nlen = strlen(nm);
        if (nlen == 0 || nlen > VFS_NAME_MAX) return -1;
        memcpy(name, nm, nlen + 1);
        struct vnode *pv = vfs_resolve(parent);
        if (!pv || !pv->ops || !pv->ops->create) {
            if (pv) vfs_release(pv);
            return -1;
        }
        if (pv->ops->create(pv, name, (mode_t)mode) != 0) {
            vfs_release(pv);
            return -1;
        }
        vfs_release(pv);
        v = vfs_resolve(path);
        if (!v) return -1;
    }
    int tfd = task_alloc_fd(v, flags, 0);
    if (tfd < 0) {
        vfs_release(v);
        return -1;
    }
    return tfd;
}

/* -------- sys_close -------- */
static int64_t sys_close(int fd) {
    if (!current_task || fd < 0 || fd >= TASK_MAX_FDS) return -1;
    struct task_fd *tfd = &current_task->fds[fd];
    if (!tfd->used) return -1;
    if (tfd->vnode) vfs_release(tfd->vnode);
    task_free_fd(fd);
    return 0;
}

/* -------- dispatcher -------- */
int64_t syscall_dispatch(uint64_t nr, struct syscall_frame *frame) {
    if (!frame) return -1;

    /* Debug: record frame address and saved r9 (args[5]) for diagnosis. */
    debug_frame_addr = (uint64_t)frame;
    debug_saved_r9 = frame->args[5];

    int64_t ret = -1;

    switch (nr) {
        case SYS_WRITE:
            ret = sys_write((int)frame->args[0],
                            (const void *)frame->args[1],
                            (size_t)frame->args[2]);
            break;
        case SYS_READ:
            ret = sys_read((int)frame->args[0],
                           (void *)frame->args[1],
                           (size_t)frame->args[2]);
            break;
        case SYS_EXIT:
            sys_exit((int)frame->args[0]);
            break;
        case SYS_GETPID:
            ret = sys_getpid();
            break;
        case SYS_YIELD:
            ret = sys_yield();
            break;
        case SYS_OPEN:
            ret = sys_open((const char *)frame->args[0],
                           (int)frame->args[1],
                           (uint32_t)frame->args[2]);
            break;
        case SYS_CLOSE:
            ret = sys_close((int)frame->args[0]);
            break;
        case SYS_FLUSH:
            tty_flush();
            ret = 0;
            break;
        case SYS_EXEC:
            ret = task_exec((const char *)frame->args[0],
                            (const char *const *)frame->args[1]);
            break;
        case SYS_GETCWD:
            if (current_task && current_task->cwd) {
                size_t cwdlen = strlen(current_task->cwd);
                char *buf = (char *)frame->args[0];
                size_t bufsz = (size_t)frame->args[1];
                if (bufsz > 0) {
                    size_t copy = cwdlen < bufsz - 1 ? cwdlen : bufsz - 1;
                    memcpy(buf, current_task->cwd, copy);
                    buf[copy] = '\0';
                    ret = (int64_t)copy;
                } else {
                    ret = 0;
                }
            } else {
                ret = -1;
            }
            break;
        case SYS_CHDIR:
            if (current_task) {
                const char *path = (const char *)frame->args[0];
                if (!path) { ret = -1; break; }

                /* Build the new path: absolute replaces cwd, relative
                 * appends to cwd. Then normalize ".." components. */
                static char newcwd[256];
                if (path[0] == '/') {
                    strcpy(newcwd, path);
                } else {
                    size_t cl = strlen(current_task->cwd);
                    size_t pl = strlen(path);
                    if (cl + pl + 2 >= sizeof(newcwd)) { ret = -1; break; }
                    strcpy(newcwd, current_task->cwd);
                    if (cl > 0 && newcwd[cl - 1] != '/') {
                        newcwd[cl++] = '/';
                    }
                    strcpy(newcwd + cl, path);
                }

                /* Normalize: resolve "." and ".." components. */
                /* Parse components, build a stack of directory names. */
                static char components[32][128];
                int ncomp = 0;
                const char *p = newcwd;
                while (*p == '/') p++;  /* skip leading slashes */
                while (*p) {
                    const char *start = p;
                    while (*p && *p != '/') p++;
                    size_t len = p - start;
                    if (len == 0) { if (*p) p++; continue; }
                    if (len == 1 && start[0] == '.') {
                        /* skip "." */
                    } else if (len == 2 && start[0] == '.' && start[1] == '.') {
                        /* pop last component */
                        if (ncomp > 0) ncomp--;
                    } else {
                        if (ncomp < 32 && len < 128) {
                            memcpy(components[ncomp], start, len);
                            components[ncomp][len] = '\0';
                            ncomp++;
                        }
                    }
                    while (*p == '/') p++;
                }

                /* Rebuild path. */
                newcwd[0] = '/';
                newcwd[1] = '\0';
                size_t pos = 1;
                for (int i = 0; i < ncomp; i++) {
                    size_t clen = strlen(components[i]);
                    if (pos + clen + 2 >= sizeof(newcwd)) break;
                    if (pos > 1) newcwd[pos++] = '/';
                    memcpy(newcwd + pos, components[i], clen);
                    pos += clen;
                }
                newcwd[pos] = '\0';
                if (pos == 1) { newcwd[0] = '/'; newcwd[1] = '\0'; }

                /* Verify the directory exists before changing cwd. */
                struct vnode *check = vfs_resolve(newcwd);
                if (!check) {
                    ret = -1;
                    break;
                }
                if (check->type != VFS_FT_DIR) {
                    vfs_release(check);
                    ret = -1;
                    break;
                }
                vfs_release(check);

                strcpy(current_task->cwd, newcwd);
                ret = 0;
            } else {
                ret = -1;
            }
            break;
        case SYS_READDIR: {
            /* args[0] = path, args[1] = index, args[2] = name buf,
             * args[3] = name buf size. Returns 1 if entry found,
             * 0 if past end, -1 on error. */
            const char *path = (const char *)frame->args[0];
            size_t index = (size_t)frame->args[1];
            char *name = (char *)frame->args[2];
            size_t name_sz = (size_t)frame->args[3];
            struct vnode *v = vfs_resolve(path);
            if (!v || !v->ops || !v->ops->readdir) {
                if (v) vfs_release(v);
                ret = -1;
                break;
            }
            uint8_t type_out = 0;
            int rc = v->ops->readdir(v, index, name, name_sz, &type_out);
            vfs_release(v);
            ret = (rc == 0) ? (int64_t)(type_out) : (rc == -1 ? 0 : -1);
            break;
        }
        case SYS_MKDIR: {
            const char *path = (const char *)frame->args[0];
            ret = vfs_mkdir(path, 0755);
            break;
        }
        case SYS_DUP2: {
            int oldfd = (int)frame->args[0];
            int newfd = (int)frame->args[1];
            if (!current_task || oldfd < 0 || oldfd >= TASK_MAX_FDS ||
                newfd < 0 || newfd >= TASK_MAX_FDS) {
                ret = -1;
                break;
            }
            if (!current_task->fds[oldfd].used) { ret = -1; break; }
            /* Close newfd if open. */
            if (current_task->fds[newfd].used && current_task->fds[newfd].vnode) {
                vfs_release(current_task->fds[newfd].vnode);
            }
            /* Copy the fd entry. */
            current_task->fds[newfd] = current_task->fds[oldfd];
            /* Increment vnode refcount. */
            if (current_task->fds[newfd].vnode) {
                current_task->fds[newfd].vnode->refcount++;
            }
            ret = newfd;
            break;
        }
        default:
            logk(KERN_WARN "SYSCALL: unknown syscall %llu from pid %llu\n",
                   nr, current_task ? current_task->pid : 0);
            ret = -1;
            break;
    }

    return ret;
}
