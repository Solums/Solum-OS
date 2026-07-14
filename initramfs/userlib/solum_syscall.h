/* solum_syscall.h — internal syscall wrappers for libsolum.
 *
 * This header is included by libc implementation files. It provides
 * the raw syscall interface that the higher-level libc functions
 * (printf, fopen, etc.) are built on top of. */
#ifndef SOLUM_SYSCALL_H
#define SOLUM_SYSCALL_H

#include <stdint.h>
#include <stddef.h>

/* Syscall numbers — must match include/kernel/syscall/syscall.h */
#define SYS_WRITE          1
#define SYS_READ           2
#define SYS_EXIT           3
#define SYS_GETPID         4
#define SYS_YIELD          5
#define SYS_OPEN           6
#define SYS_CLOSE          7
#define SYS_LSEEK          8
#define SYS_FORK          12
#define SYS_WAIT          13
#define SYS_BRK           14
#define SYS_FLUSH         17
#define SYS_EXEC          18
#define SYS_GETCWD        19
#define SYS_CHDIR         20
#define SYS_READDIR       21
#define SYS_MKDIR         22
#define SYS_DUP2          23
#define SYS_UNLINK        24
#define SYS_STAT          25
#define SYS_FSTAT         26
#define SYS_UNAME         27
#define SYS_TIME          28
#define SYS_GETTIMEOFDAY  29
#define SYS_PIPE          30
#define SYS_DUP           31
#define SYS_KILL          36
#define SYS_SIGNAL        37
#define SYS_WAITPID       39
#define SYS_HOSTNAME      41
#define SYS_ENV_GET       42
#define SYS_ENV_SET       43
#define SYS_GETPPID       45
#define SYS_SBRK          46

/* Open flags */
#define O_RDONLY  0
#define O_WRONLY  1
#define O_RDWR    2
#define O_CREAT   0x100
#define O_TRUNC   0x200
#define O_APPEND  0x400

/* Seek whence */
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

/* Low-level syscall wrappers (x86_64). */
static inline long __sc3(long n, long a1, long a2, long a3) {
    long ret;
    __asm__ volatile ("syscall" : "=a"(ret)
        : "a"(n), "D"(a1), "S"(a2), "d"(a3)
        : "rcx", "r11", "memory");
    return ret;
}
static inline long __sc0(long n) { return __sc3(n, 0, 0, 0); }
static inline long __sc1(long n, long a1) { return __sc3(n, a1, 0, 0); }
static inline long __sc2(long n, long a1, long a2) { return __sc3(n, a1, a2, 0); }

static inline long __sc6(long n, long a1, long a2, long a3, long a4, long a5, long a6) {
    long ret;
    register long r10 __asm__("r10") = a4;
    register long r8  __asm__("r8")  = a5;
    register long r9  __asm__("r9")  = a6;
    __asm__ volatile ("syscall" : "=a"(ret)
        : "a"(n), "D"(a1), "S"(a2), "d"(a3), "r"(r10), "r"(r8), "r"(r9)
        : "rcx", "r11", "memory");
    return ret;
}

/* Thin wrappers used by libc. */
static inline long sys_write(int fd, const void *buf, size_t n) { return __sc3(SYS_WRITE, fd, (long)buf, n); }
static inline long sys_read(int fd, void *buf, size_t n) { return __sc3(SYS_READ, fd, (long)buf, n); }
static inline void sys_exit(int code) { __sc1(SYS_EXIT, code); for(;;); }
static inline int sys_open(const char *p, int f, int m) { return (int)__sc3(SYS_OPEN, (long)p, f, m); }
static inline int sys_close(int fd) { return (int)__sc1(SYS_CLOSE, fd); }
static inline long sys_lseek(int fd, long off, int w) { return __sc3(SYS_LSEEK, fd, off, w); }
static inline int sys_unlink(const char *p) { return (int)__sc1(SYS_UNLINK, (long)p); }
static inline int sys_mkdir(const char *p) { return (int)__sc1(SYS_MKDIR, (long)p); }
static inline int sys_dup(int fd) { return (int)__sc1(SYS_DUP, fd); }
static inline int sys_dup2(int a, int b) { return (int)__sc2(SYS_DUP2, a, b); }
static inline int sys_pipe(int f[2]) { return (int)__sc1(SYS_PIPE, (long)f); }
static inline long sys_brk(long addr) { return __sc1(SYS_BRK, addr); }
static inline long sys_sbrk(long inc) { return __sc1(SYS_SBRK, inc); }
static inline long sys_getpid(void) { return __sc0(SYS_GETPID); }
static inline int sys_fork(void) { return (int)__sc0(SYS_FORK); }
static inline int sys_exec(const char *p, char *const av[]) { return (int)__sc2(SYS_EXEC, (long)p, (long)av); }
static inline int sys_waitpid(int pid, int *st, int opt) { return (int)__sc3(SYS_WAITPID, pid, (long)st, opt); }
static inline int sys_chdir(const char *p) { return (int)__sc1(SYS_CHDIR, (long)p); }
static inline long sys_getcwd(char *b, size_t s) { return __sc2(SYS_GETCWD, (long)b, s); }
static inline int sys_readdir(const char *p, unsigned long i, char *n, size_t ns) { return (int)__sc3(SYS_READDIR, (long)p, i, (long)n); }

#endif /* SOLUM_SYSCALL_H */
