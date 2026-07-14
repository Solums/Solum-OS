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
 * pipefs -- anonymous pipes for shell pipelines.
 *
 * A pipe is a fixed-size ring buffer with two endpoints: a read end
 * and a write end. Reads block (yield) when the buffer is empty;
 * writes block when the buffer is full. There's no filesystem path --
 * pipe_create() returns two fds that share a single pipe object.
 *
 * The ring buffer size is 4 KiB (one page), which is small but enough
 * for typical `cmd1 | cmd2` usage where cmd1 produces output faster
 * than cmd2 consumes it.
 */

#include <stdint.h>
#include <stdbool.h>
#include "kernel/fs/vfs.h"
#include "kernel/proc/proc.h"
#include "kernel/mm/kmalloc.h"
#include "libc/string.h"
#include "kernel/msg/logk.h"

#define PIPE_SIZE 65536

struct pipe_inode {
    uint8_t  buf[PIPE_SIZE];
    size_t   read_pos;
    size_t   write_pos;
    size_t   bytes_in;
    bool     read_end_closed;
    bool     write_end_closed;
    int      refcount;   /* number of vnodes pointing at this pipe_inode */
    struct waitq reader_wq;   /* tasks blocked in pipe_read */
    struct waitq writer_wq;   /* tasks blocked in pipe_write */
};

/* -------- vnode ops -------- */

static ssize_t pipe_read(struct file *f, void *buf, size_t count) {
    struct pipe_inode *p = (struct pipe_inode *)f->vnode->fs_data;
    if (!p) return -1;

    /* Block until data is available or the write end is closed. */
    while (p->bytes_in == 0) {
        if (p->write_end_closed) {
            return 0;  /* EOF */
        }
        waitq_wait(&p->reader_wq);
    }

    size_t to_read = count < p->bytes_in ? count : p->bytes_in;
    for (size_t i = 0; i < to_read; i++) {
        ((uint8_t *)buf)[i] = p->buf[p->read_pos];
        p->read_pos = (p->read_pos + 1) % PIPE_SIZE;
    }
    p->bytes_in -= to_read;
    f->offset = 0;

    /* If a writer is blocked waiting for space, wake it. */
    waitq_wake_one(&p->writer_wq);
    return (ssize_t)to_read;
}

static ssize_t pipe_write(struct file *f, const void *buf, size_t count) {
    struct pipe_inode *p = (struct pipe_inode *)f->vnode->fs_data;
    if (!p) return -1;
    if (p->read_end_closed) {
        return -1;
    }

    size_t written = 0;
    while (written < count) {
        while (p->bytes_in == PIPE_SIZE) {
            if (p->read_end_closed) return -1;
            waitq_wait(&p->writer_wq);
        }
        size_t space = PIPE_SIZE - p->bytes_in;
        size_t chunk = count - written;
        if (chunk > space) chunk = space;
        for (size_t i = 0; i < chunk; i++) {
            p->buf[p->write_pos] = ((const uint8_t *)buf)[written + i];
            p->write_pos = (p->write_pos + 1) % PIPE_SIZE;
        }
        p->bytes_in += chunk;
        written += chunk;
    }
    f->offset = 0;

    /* If a reader is blocked waiting for data, wake it. */
    waitq_wake_one(&p->reader_wq);
    return (ssize_t)written;
}

static off_t pipe_lseek(struct file *f, off_t offset, int whence) {
    (void)offset; (void)whence;
    /* Pipes are not seekable. Return current offset (0). */
    return f->offset;
}

static void pipe_release(struct vnode *v) {
    struct pipe_inode *p = (struct pipe_inode *)v->fs_data;
    if (!p) return;
    /* Mark the appropriate end closed. We identify which end via the
     * vnode's name ("r" or "w"). */
    if (v->name[0] == 'r') p->read_end_closed = true;
    else if (v->name[0] == 'w') p->write_end_closed = true;
    /* Decrement the refcount; free the buffer only when both ends
     * have been released. Clear fs_data on THIS vnode so a second
     * release is a no-op. */
    v->fs_data = NULL;
    p->refcount--;
    if (p->refcount <= 0) {
        kfree(p);
    }
}

static const struct vnode_ops pipe_ops = {
    .lookup  = NULL,
    .read    = pipe_read,
    .write   = pipe_write,
    .lseek   = pipe_lseek,
    .ioctl   = NULL,
    .create  = NULL,
    .mkdir   = NULL,
    .unlink  = NULL,
    .readdir = NULL,
    .release = pipe_release,
};

/* -------- pipe_create: allocate a pipe and return two fds -------- */

int pipe_create(int *fd0_out, int *fd1_out) {
    if (!current_task || !fd0_out || !fd1_out) return -1;

    /* Allocate the shared pipe buffer. */
    struct pipe_inode *p = (struct pipe_inode *)kmalloc(sizeof(struct pipe_inode));
    if (!p) return -1;
    memset(p, 0, sizeof(*p));
    p->refcount = 2;   /* two vnodes (read + write) will reference it */

    /* Allocate two vnodes (read end + write end) sharing the same
     * pipe_inode. */
    struct vnode *rv = (struct vnode *)kmalloc(sizeof(struct vnode));
    struct vnode *wv = (struct vnode *)kmalloc(sizeof(struct vnode));
    if (!rv || !wv) {
        if (rv) kfree(rv);
        if (wv) kfree(wv);
        kfree(p);
        return -1;
    }
    memset(rv, 0, sizeof(*rv));
    memset(wv, 0, sizeof(*wv));

    rv->name[0] = 'r'; rv->name[1] = '\0';
    rv->type = VFS_FT_PIPE;
    rv->ops = &pipe_ops;
    rv->fs_data = p;
    rv->refcount = 1;

    wv->name[0] = 'w'; wv->name[1] = '\0';
    wv->type = VFS_FT_PIPE;
    wv->ops = &pipe_ops;
    wv->fs_data = p;
    wv->refcount = 1;

    /* Allocate two fds. */
    int rfd = task_alloc_fd(rv, O_RDONLY, 0);
    if (rfd < 0) {
        kfree(rv); kfree(wv); kfree(p);
        return -1;
    }
    int wfd = task_alloc_fd(wv, O_WRONLY, 0);
    if (wfd < 0) {
        task_free_fd(rfd);
        vfs_release(rv);
        kfree(wv); kfree(p);
        return -1;
    }

    *fd0_out = rfd;
    *fd1_out = wfd;
    logk(KERN_INFO "PIPE: created rfd=%d wfd=%d\n", rfd, wfd);
    return 0;
}
