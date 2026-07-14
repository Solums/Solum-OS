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

#include <stdint.h>
#include "kernel/syscall/syscall.h"
#include "kernel/proc/proc.h"
#include "kernel/fs/vfs.h"
#include "kernel/mm/pmm.h"
#include "kernel/mm/vmm.h"
#include "boot/li_req.h"
#include "proc/proc_arch.h"
#include "drivers/tty.h"
#include "kernel/msg/printk.h"
#include "kernel/msg/logk.h"
#include "solum.h"
#include "libc/string.h"

/* Forward decl from proc.c. */
extern task_t *current_task;

/* -------- Path resolution --------
 *
 * Resolve a (possibly relative) path against the current task's cwd
 * into an absolute path. If `path` starts with '/', it's already
 * absolute and is copied as-is. Otherwise, cwd + "/" + path is built.
 *
 * `out` must be at least VFS_MAX_PATH bytes. Returns 0 on success. */
static int resolve_path(const char *path, char *out, size_t outsz) {
    if (!path || !out || outsz == 0) return -1;
    if (path[0] == '/') {
        size_t l = strlen(path);
        if (l >= outsz) l = outsz - 1;
        memcpy(out, path, l);
        out[l] = '\0';
        return 0;
    }
    /* Relative: prepend cwd. */
    if (!current_task || !current_task->cwd) return -1;
    size_t cl = strlen(current_task->cwd);
    size_t pl = strlen(path);
    if (cl + 1 + pl + 1 > outsz) return -1;
    memcpy(out, current_task->cwd, cl);
    /* Ensure cwd ends with '/'. */
    if (cl > 0 && out[cl - 1] != '/') {
        out[cl++] = '/';
    }
    memcpy(out + cl, path, pl + 1);
    return 0;
}

/* -------- User-pointer validation -------- */

bool is_user_ptr(const void *p, size_t len) {
    uint64_t addr = (uint64_t)p;
    /* NULL pointer or wrap-around check. */
    if (addr == 0) return false;
    if (len == 0) return true;  /* zero-length access is always "safe" */
    /* Check for overflow: addr + len must not wrap. */
    if (addr > USER_ADDR_MAX - len + 1) return false;
    /* Must be entirely in user range [0, USER_ADDR_MAX). */
    if (addr + len > USER_ADDR_MAX) return false;
    /* Must not be in the kernel higher-half (>= 0xFFFF800000000000). */
    if (addr >= 0xFFFF800000000000ull) return false;
    return true;
}

int copy_from_user(void *dst, const void *src, size_t len) {
    if (!is_user_ptr(src, len)) return -1;
    memcpy(dst, src, len);
    return 0;
}

int copy_to_user(void *dst, const void *src, size_t len) {
    if (!is_user_ptr(dst, len)) return -1;
    memcpy(dst, src, len);
    return 0;
}

/* Debug: track the frame pointer received by syscall_dispatch. */
volatile uint64_t debug_frame_addr = 0;
volatile uint64_t debug_saved_r9 = 0;

/* -------- struct stat layout (matches the user-side solum_user.h) --------
 * Keep this in sync with the user-space definition. */
struct solum_stat {
    uint64_t st_dev;
    uint64_t st_ino;
    uint32_t st_mode;
    uint32_t st_nlink;
    uint32_t st_uid;
    uint32_t st_gid;
    uint64_t st_size;
    uint64_t st_atime;
    uint64_t st_mtime;
    uint64_t st_ctime;
    uint8_t  st_type;
    uint8_t  _pad[7];
};

struct solum_utsname {
    char sysname[32];
    char nodename[64];
    char release[64];
    char version[64];
    char machine[32];
};

struct timeval_like {
    uint64_t tv_sec;
    uint64_t tv_usec;
};

/* -------- sys_write -------- */
static int64_t sys_write(int fd, const void *buf, size_t count) {
    if (!current_task || fd < 0 || fd >= TASK_MAX_FDS) return -1;
    if (count > 0 && !is_user_ptr(buf, count)) return -1;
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
    if (count > 0 && !is_user_ptr(buf, count)) return -1;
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

/* -------- sys_getppid -------- */
static int64_t sys_getppid(void) {
    if (!current_task || !current_task->parent) return 0;
    return (int64_t)current_task->parent->pid;
}

/* -------- sys_yield -------- */
static int64_t sys_yield(void) {
    task_yield();
    return 0;
}

/* -------- sys_open -------- */
static int64_t sys_open(const char *path, int flags, uint32_t mode) {
    if (!current_task || !path) return -1;
    if (!is_user_ptr(path, 1)) return -1;
    /* Resolve relative paths against cwd. */
    char abs_path[VFS_MAX_PATH];
    if (resolve_path(path, abs_path, sizeof(abs_path)) != 0) return -1;
    struct vnode *v = vfs_resolve(abs_path);
    if (!v) {
        if (!(flags & O_CREAT)) return -1;
        /* Create the file via parent directory. */
        char parent[VFS_MAX_PATH];
        char name[VFS_NAME_MAX + 1];
        const char *slash = strrchr(abs_path, '/');
        if (!slash) return -1;
        size_t plen = (size_t)(slash - abs_path);
        if (plen == 0) { parent[0] = '/'; parent[1] = '\0'; }
        else { memcpy(parent, abs_path, plen); parent[plen] = '\0'; }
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
        v = vfs_resolve(abs_path);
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

/* -------- sys_lseek -------- */
static int64_t sys_lseek(int fd, int64_t offset, int whence) {
    if (!current_task || fd < 0 || fd >= TASK_MAX_FDS) return -1;
    struct task_fd *tfd = &current_task->fds[fd];
    if (!tfd->used || !tfd->vnode || !tfd->vnode->ops || !tfd->vnode->ops->lseek) return -1;
    struct file f = { .vnode = tfd->vnode, .flags = tfd->flags, .offset = tfd->offset };
    off_t r = tfd->vnode->ops->lseek(&f, (off_t)offset, whence);
    if (r >= 0) tfd->offset = f.offset;
    return r;
}

/* -------- sys_dup -------- */
static int64_t sys_dup(int oldfd) {
    if (!current_task || oldfd < 0 || oldfd >= TASK_MAX_FDS) return -1;
    struct task_fd *src = &current_task->fds[oldfd];
    if (!src->used || !src->vnode) return -1;
    int nfd = task_alloc_fd(src->vnode, src->flags, src->offset);
    if (nfd < 0) return -1;
    src->vnode->refcount++;
    return nfd;
}

/* -------- sys_unlink -------- */
static int64_t sys_unlink(const char *path) {
    if (!path || !is_user_ptr(path, 1)) return -1;
    char abs_path[VFS_MAX_PATH];
    if (resolve_path(path, abs_path, sizeof(abs_path)) != 0) return -1;
    return vfs_unlink(abs_path);
}

/* -------- sys_stat -------- */
static int64_t sys_stat(const char *path, void *buf) {
    if (!path || !buf) return -1;
    if (!is_user_ptr(path, 1)) return -1;
    if (!is_user_ptr(buf, sizeof(struct solum_stat))) return -1;
    char abs_path[VFS_MAX_PATH];
    if (resolve_path(path, abs_path, sizeof(abs_path)) != 0) return -1;
    struct vnode *v = vfs_resolve(abs_path);
    if (!v) return -1;
    struct solum_stat *st = (struct solum_stat *)buf;
    memset(st, 0, sizeof(*st));
    st->st_ino = (uint64_t)(uintptr_t)v;
    st->st_size = v->size;
    st->st_nlink = 1;
    st->st_uid = 0;
    st->st_gid = 0;
    st->st_type = v->type;
    /* Encode type into st_mode (POSIX-ish). */
    switch (v->type) {
        case VFS_FT_DIR:     st->st_mode = 0040755; break;
        case VFS_FT_CHARDEV: st->st_mode = 0020644; break;
        case VFS_FT_PIPE:    st->st_mode = 0010644; break;
        default:             st->st_mode = 0100644; break;
    }
    vfs_release(v);
    return 0;
}

/* -------- sys_fstat -------- */
static int64_t sys_fstat(int fd, void *buf) {
    if (!current_task || fd < 0 || fd >= TASK_MAX_FDS || !buf) return -1;
    struct task_fd *tfd = &current_task->fds[fd];
    if (!tfd->used || !tfd->vnode) return -1;
    struct solum_stat *st = (struct solum_stat *)buf;
    memset(st, 0, sizeof(*st));
    st->st_ino = (uint64_t)(uintptr_t)tfd->vnode;
    st->st_size = tfd->vnode->size;
    st->st_nlink = 1;
    st->st_type = tfd->vnode->type;
    switch (tfd->vnode->type) {
        case VFS_FT_DIR:     st->st_mode = 0040755; break;
        case VFS_FT_CHARDEV: st->st_mode = 0020644; break;
        case VFS_FT_PIPE:    st->st_mode = 0010644; break;
        default:             st->st_mode = 0100644; break;
    }
    return 0;
}

/* -------- hostname helpers --------
 *
 * The hostname is persisted in /System/Config/HostName. sys_hostname
 * reads/writes that file so the value survives across processes (the
 * old static-buffer approach lost the name on every process exit and
 * was hardcoded to "solum"). sys_uname reads the same file for
 * nodename so uname -n agrees with hostname. */

static void hostname_read_from_file(char *out, size_t outsz) {
    if (!out || outsz == 0) return;
    out[0] = '\0';
    int fd = vfs_open("/System/Config/HostName", O_RDONLY, 0);
    if (fd < 0) {
        strncpy(out, "solum", outsz - 1);
        out[outsz - 1] = '\0';
        return;
    }
    ssize_t n = vfs_read(fd, out, outsz - 1);
    vfs_close(fd);
    if (n < 0) n = 0;
    out[n] = '\0';
    /* Trim trailing whitespace/newlines. */
    while (n > 0 && (out[n - 1] == '\n' || out[n - 1] == '\r' || out[n - 1] == ' ')) {
        out[--n] = '\0';
    }
    if (n == 0) {
        strncpy(out, "solum", outsz - 1);
        out[outsz - 1] = '\0';
    }
}

static void hostname_write_to_file(const char *name) {
    if (!name) return;
    int fd = vfs_open("/System/Config/HostName", O_WRONLY | O_TRUNC, 0644);
    if (fd < 0) {
        fd = vfs_open("/System/Config/HostName", O_WRONLY | O_CREAT, 0644);
    }
    if (fd < 0) return;
    size_t l = strlen(name);
    vfs_write(fd, name, l);
    vfs_write(fd, "\n", 1);
    vfs_close(fd);
}

/* -------- sys_uname -------- */
static int64_t sys_uname(void *buf) {
    if (!buf) return -1;
    if (!is_user_ptr(buf, sizeof(struct solum_utsname))) return -1;
    struct solum_utsname *u = (struct solum_utsname *)buf;
    memset(u, 0, sizeof(*u));
    strcpy(u->sysname, "Solum OS");
    /* Read nodename from /System/Config/HostName (dynamic, not hardcoded). */
    hostname_read_from_file(u->nodename, sizeof(u->nodename));
    strcpy(u->release, VERSION);
    strcpy(u->version, VER_FUL);
#if defined(__x86_64__)
    strcpy(u->machine, "x86_64");
#elif defined(__aarch64__)
    strcpy(u->machine, "aarch64");
#elif defined(__riscv) && __riscv_xlen == 64
    strcpy(u->machine, "riscv64");
#else
    strcpy(u->machine, "unknown");
#endif
    return 0;
}

/* -------- sys_time -------- */
#ifdef __x86_64__
#include "drivers/rtc.h"
static uint64_t boot_time = 0;
void time_init(void) { boot_time = rtc_get_epoch(); }
static int64_t sys_time(void) {
    extern uint64_t scheduler_ticks;
    return (int64_t)(boot_time + scheduler_ticks / 100);
}
static int64_t sys_gettimeofday(void *tv) {
    if (!tv) return -1;
    extern uint64_t scheduler_ticks;
    struct timeval_like *t = (struct timeval_like *)tv;
    t->tv_sec = boot_time + scheduler_ticks / 100;
    t->tv_usec = (scheduler_ticks % 100) * 10000;
    return 0;
}
#else
static int64_t sys_time(void) {
    extern uint64_t scheduler_ticks;
    return (int64_t)(scheduler_ticks / 100);
}
static int64_t sys_gettimeofday(void *tv) {
    if (!tv) return -1;
    extern uint64_t scheduler_ticks;
    struct timeval_like *t = (struct timeval_like *)tv;
    t->tv_sec = scheduler_ticks / 100;
    t->tv_usec = (scheduler_ticks % 100) * 10000;
    return 0;
}
#endif

/* -------- sys_pipe -------- */
extern int pipe_create(int *fd0, int *fd1);   /* defined in pipefs */
static int64_t sys_pipe(void *fds_out) {
    if (!fds_out) return -1;
    if (!is_user_ptr(fds_out, sizeof(int) * 2)) return -1;
    int fds[2] = { -1, -1 };
    int rc = pipe_create(&fds[0], &fds[1]);
    if (rc < 0) return -1;
    memcpy(fds_out, fds, sizeof(fds));
    return 0;
}

/* -------- sys_kill -------- */
static int64_t sys_kill(int64_t pid, int sig) {
    return task_kill((uint64_t)pid, sig);
}

/* -------- sys_signal -------- */
static int64_t sys_signal(int sig, uint64_t handler) {
    return (int64_t)task_signal(sig, handler);
}

/* -------- sys_alarm -------- */
static int64_t sys_alarm(uint32_t seconds) {
    (void)seconds;
    /* TODO: implement alarm via a per-task timer. */
    return 0;
}

/* -------- sys_fork -------- */
static int64_t sys_fork(void *arch_frame) {
    return task_fork(arch_frame);
}

/* -------- sys_waitpid -------- */
static int64_t sys_waitpid(int64_t pid, void *status_out, int options) {
    return task_wait(pid, (int *)status_out, options);
}

/* -------- sys_brk -------- */
static int64_t sys_brk(uint64_t new_brk) {
    return (int64_t)task_brk(new_brk);
}

/* -------- sys_sbrk -------- */
static int64_t sys_sbrk(int64_t increment) {
    if (!current_task) return -1;
    uint64_t old = current_task->brk_cur;
    if (increment == 0) return (int64_t)old;
    uint64_t new_brk = old + (uint64_t)increment;
    uint64_t r = task_brk(new_brk);
    if (r != new_brk) return -1;
    return (int64_t)old;
}

/* -------- sys_map_at --------
 * Map `count` fresh physical pages at virtual address `vaddr` in the
 * current task's address space. Returns the virtual address on success,
 * or -1 on failure. Used by ld.so to load shared libraries at their
 * proper virtual addresses (PT_LOAD segments). */
static int64_t sys_map_at(uint64_t vaddr, uint64_t count, uint32_t prot) {
    if (!current_task || count == 0) return -1;
    if (vaddr >= USER_ADDR_MAX) return -1;

    uint32_t flags = VMM_MAP_USER;
    if (prot & 1) flags |= VMM_MAP_READ;
    if (prot & 2) flags |= VMM_MAP_WRITE;
    if (prot & 4) flags |= VMM_MAP_EXEC;

    uint64_t phys = pmm_alloc_range((size_t)count);
    if (phys == PMM_INVALID_PAGE) return -1;

    void *vp = phys_to_virt(phys);
    if (!vp) { pmm_free_range(phys, (size_t)count); return -1; }
    memset(vp, 0, count * PMM_PAGE_SIZE);

    if (!arch_task_map_user(current_task->page_table_root,
                            vaddr, phys, (size_t)count, flags)) {
        pmm_free_range(phys, (size_t)count);
        return -1;
    }
    return (int64_t)vaddr;
}

/* -------- sys_getuid / setuid / getgid / setgid (stubs) -------- */
static int64_t sys_getuid(void) { return 0; }
static int64_t sys_setuid(uint32_t uid) { (void)uid; return 0; }
static int64_t sys_getgid(void) { return 0; }
static int64_t sys_setgid(uint32_t gid) { (void)gid; return 0; }

/* -------- sys_chmod -------- */
static int64_t sys_chmod(const char *path, uint32_t mode) {
    (void)path; (void)mode;
    /* ramfs doesn't track mode per-file in a way we can mutate yet. */
    return 0;
}

/* -------- sys_hostname -------- */
static int64_t sys_hostname(void *buf, size_t bufsz, const char *set) {
    if (set) {
        /* Write new hostname to /System/Config/HostName. */
        hostname_write_to_file(set);
        return 0;
    }
    if (!buf) return -1;
    char tmp[64];
    hostname_read_from_file(tmp, sizeof(tmp));
    size_t l = strlen(tmp);
    if (l >= bufsz) l = bufsz - 1;
    memcpy(buf, tmp, l);
    ((char *)buf)[l] = '\0';
    return (int64_t)l;
}

/* -------- sys_env_get / env_set -------- */
static int64_t sys_env_get(const char *name, void *out, size_t outsz) {
    return task_env_get(name, (char *)out, outsz);
}

static int64_t sys_env_set(const char *name, const char *value) {
    return task_env_set(name, value);
}

/* -------- sys_reboot -------- */
static int64_t sys_reboot(uint32_t magic) {
    if (magic != 0x12345678) return -1;
    logk(KERN_EMERG "REBOOT: resetting\n");
#if defined(__x86_64__)
    /* Triple-fault to reset (CPU resets). */
    __asm__ volatile ("cli");
    static struct idt_ptr_broken { uint16_t lim; uint64_t base; } bad;
    bad.lim = 0;
    bad.base = 0;
    __asm__ volatile ("lidt %0" : : "m"(bad));
    __asm__ volatile ("int $0x03");
#elif defined(__aarch64__)
    /* PSCI SYSTEM_RESET: call SMC with fid=0x84000009 */
    __asm__ volatile (
        "mov x0, #0x84000009\n\t"
        "hvc #0\n\t"
        :
        :
        : "x0", "memory"
    );
#elif defined(__riscv) && __riscv_xlen == 64
    /* RISC-V: write to the test finisher device (QEMU virt) */
    __asm__ volatile (
        "li t0, 0x100000\n\t"
        "li t1, 0x5555\n\t"
        "sw t1, 0(t0)\n\t"
        :
        :
        : "t0", "t1", "memory"
    );
#endif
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
        case SYS_GETPPID:
            ret = sys_getppid();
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
        case SYS_LSEEK:
            ret = sys_lseek((int)frame->args[0],
                            (int64_t)frame->args[1],
                            (int)frame->args[2]);
            break;
        case SYS_DUP:
            ret = sys_dup((int)frame->args[0]);
            break;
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
                if (bufsz > 0 && is_user_ptr(buf, bufsz)) {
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
                if (!path || !is_user_ptr(path, 1)) { ret = -1; break; }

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
                static char components[32][128];
                int ncomp = 0;
                const char *p = newcwd;
                while (*p == '/') p++;
                while (*p) {
                    const char *start = p;
                    while (*p && *p != '/') p++;
                    size_t len = p - start;
                    if (len == 0) { if (*p) p++; continue; }
                    if (len == 1 && start[0] == '.') {
                        /* skip "." */
                    } else if (len == 2 && start[0] == '.' && start[1] == '.') {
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
            const char *path = (const char *)frame->args[0];
            size_t index = (size_t)frame->args[1];
            char *name = (char *)frame->args[2];
            size_t name_sz = (size_t)frame->args[3];
            if (!path || !is_user_ptr(path, 1)) { ret = -1; break; }
            if (name_sz == 0 || !is_user_ptr(name, name_sz)) { ret = -1; break; }
            char abs_path[VFS_MAX_PATH];
            if (resolve_path(path, abs_path, sizeof(abs_path)) != 0) { ret = -1; break; }
            struct vnode *v = vfs_resolve(abs_path);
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
            if (!path || !is_user_ptr(path, 1)) { ret = -1; break; }
            char abs_path[VFS_MAX_PATH];
            if (resolve_path(path, abs_path, sizeof(abs_path)) != 0) { ret = -1; break; }
            ret = vfs_mkdir(abs_path, 0755);
            break;
        }
        case SYS_UNLINK: {
            ret = sys_unlink((const char *)frame->args[0]);
            break;
        }
        case SYS_STAT: {
            ret = sys_stat((const char *)frame->args[0],
                           (void *)frame->args[1]);
            break;
        }
        case SYS_FSTAT: {
            ret = sys_fstat((int)frame->args[0],
                            (void *)frame->args[1]);
            break;
        }
        case SYS_UNAME: {
            ret = sys_uname((void *)frame->args[0]);
            break;
        }
        case SYS_TIME: {
            ret = sys_time();
            break;
        }
        case SYS_GETTIMEOFDAY: {
            ret = sys_gettimeofday((void *)frame->args[0]);
            break;
        }
        case SYS_PIPE: {
            ret = sys_pipe((void *)frame->args[0]);
            break;
        }
        case SYS_KILL: {
            ret = sys_kill((int64_t)frame->args[0],
                           (int)frame->args[1]);
            break;
        }
        case SYS_SIGNAL: {
            ret = sys_signal((int)frame->args[0],
                             (uint64_t)frame->args[1]);
            break;
        }
        case SYS_ALARM: {
            ret = sys_alarm((uint32_t)frame->args[0]);
            break;
        }
        case SYS_FORK: {
            ret = sys_fork((void *)frame->arch_frame);
            break;
        }
        case SYS_WAITPID: {
            ret = sys_waitpid((int64_t)frame->args[0],
                              (void *)frame->args[1],
                              (int)frame->args[2]);
            break;
        }
        case SYS_WAIT: {
            /* Old-style wait: any child, block. */
            ret = sys_waitpid(-1, (void *)frame->args[0], 0);
            break;
        }
        case SYS_BRK: {
            ret = sys_brk((uint64_t)frame->args[0]);
            break;
        }
        case SYS_SBRK: {
            ret = sys_sbrk((int64_t)frame->args[0]);
            break;
        }
        case SYS_MAP_AT: {
            ret = sys_map_at(frame->args[0], frame->args[1],
                             (uint32_t)frame->args[2]);
            break;
        }
        case SYS_GETUID: ret = sys_getuid(); break;
        case SYS_SETUID: ret = sys_setuid((uint32_t)frame->args[0]); break;
        case SYS_GETGID: ret = sys_getgid(); break;
        case SYS_SETGID: ret = sys_setgid((uint32_t)frame->args[0]); break;
        case SYS_CHMOD: {
            ret = sys_chmod((const char *)frame->args[0],
                            (uint32_t)frame->args[1]);
            break;
        }
        case SYS_HOSTNAME: {
            ret = sys_hostname((void *)frame->args[0],
                               (size_t)frame->args[1],
                               (const char *)frame->args[2]);
            break;
        }
        case SYS_ENV_GET: {
            ret = sys_env_get((const char *)frame->args[0],
                              (void *)frame->args[1],
                              (size_t)frame->args[2]);
            break;
        }
        case SYS_ENV_SET: {
            ret = sys_env_set((const char *)frame->args[0],
                              (const char *)frame->args[1]);
            break;
        }
        case SYS_REBOOT: {
            ret = sys_reboot((uint32_t)frame->args[0]);
            break;
        }
        default:
            logk(KERN_WARN "SYSCALL: unknown syscall %llu from pid %llu\n",
                   nr, current_task ? current_task->pid : 0);
            ret = -1;
            break;
    }

    /* Before returning to user mode, check for pending signals. */
    task_check_signals();

    return ret;
}
