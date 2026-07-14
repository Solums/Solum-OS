/*
 * Shared header for Solum OS user programs.
 * Provides syscall wrappers and basic libc functions.
 *
 * Solum OS 1.0-beta.1 user API surface:
 *   - File I/O: open/close/read/write/lseek/dup/dup2/pipe
 *   - Process:  fork/exec/exit/wait/waitpid/getpid/getppid/yield
 *   - Memory:   brk/sbrk
 *   * Signals:  kill/signal
 *   - FS:       mkdir/readdir/unlink/stat/fstat/chmod
 *   - Info:     uname/time/gettimeofday/getcwd/chdir/hostname
 *   - Env:      env_get/env_set
 *   - Identity: getuid/setuid/getgid/setgid (stubs)
 *   - Misc:     flush/reboot
 */

#ifndef SOLUM_USER_H
#define SOLUM_USER_H

typedef unsigned long size_t;
typedef long ssize_t;
typedef long off_t;

#ifndef NULL
#define NULL ((void *)0)
#endif

/* Syscall numbers -- must match include/kernel/syscall/syscall.h */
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
#define SYS_MMAP          15
#define SYS_MUNMAP        16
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
#define SYS_GETUID        32
#define SYS_SETUID        33
#define SYS_GETGID        34
#define SYS_SETGID        35
#define SYS_KILL          36
#define SYS_SIGNAL        37
#define SYS_ALARM         38
#define SYS_WAITPID       39
#define SYS_CHMOD         40
#define SYS_HOSTNAME      41
#define SYS_ENV_GET       42
#define SYS_ENV_SET       43
#define SYS_REBOOT        44
#define SYS_GETPPID       45
#define SYS_SBRK          46

/* Open flags */
#define O_RDONLY  0
#define O_WRONLY  1
#define O_RDWR    2
#define O_CREAT   0x100
#define O_TRUNC   0x200
#define O_APPEND  0x400
#define O_DIRECTORY 0x800
#define O_EXCL    0x1000

/* Seek whence */
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

/* waitpid options */
#define WNOHANG 1

/* Signal numbers */
#define SIGHUP    1
#define SIGINT    2
#define SIGQUIT   3
#define SIGILL    4
#define SIGTRAP   5
#define SIGABRT   6
#define SIGFPE    8
#define SIGKILL   9
#define SIGUSR1   10
#define SIGSEGV   11
#define SIGUSR2   12
#define SIGPIPE   13
#define SIGALRM   14
#define SIGTERM   15
#define SIGCHLD   17
#define SIGCONT   18
#define SIGSTOP   19
#define SIGTSTP   20

#define SIG_DFL_  ((long)0)
#define SIG_IGN_  ((long)1)

/* -------- Syscall wrappers (x86_64) -------- */

static inline long syscall3(long n, long a1, long a2, long a3) {
    long ret;
    __asm__ volatile ("syscall" : "=a"(ret)
        : "a"(n), "D"(a1), "S"(a2), "d"(a3)
        : "rcx", "r11", "memory");
    return ret;
}
static inline long syscall0(long n)  { return syscall3(n, 0, 0, 0); }
static inline long syscall1(long n, long a1) { return syscall3(n, a1, 0, 0); }
static inline long syscall2(long n, long a1, long a2) { return syscall3(n, a1, a2, 0); }

static inline long syscall4(long n, long a1, long a2, long a3, long a4) {
    long ret;
    register long r10 __asm__("r10") = a4;
    __asm__ volatile ("syscall" : "=a"(ret)
        : "a"(n), "D"(a1), "S"(a2), "d"(a3), "r"(r10)
        : "rcx", "r11", "memory");
    return ret;
}

static inline long syscall5(long n, long a1, long a2, long a3, long a4, long a5) {
    long ret;
    register long r10 __asm__("r10") = a4;
    register long r8  __asm__("r8")  = a5;
    __asm__ volatile ("syscall" : "=a"(ret)
        : "a"(n), "D"(a1), "S"(a2), "d"(a3), "r"(r10), "r"(r8)
        : "rcx", "r11", "memory");
    return ret;
}

/* -------- String functions -------- */
static inline size_t strlen_(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
static inline int strcmp_(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}
static inline int strncmp_(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (a[i] != b[i]) return (unsigned char)a[i] - (unsigned char)b[i];
        if (!a[i]) return 0;
    }
    return 0;
}
static inline const char *strchr_(const char *s, int c) {
    while (*s) { if (*s == (char)c) return s; s++; }
    return NULL;
}
static inline char *strchr_mut_(char *s, int c) {
    while (*s) { if (*s == (char)c) return s; s++; }
    return NULL;
}
static inline void *memset_(void *d, int c, size_t n) {
    char *p = d; while (n--) *p++ = c; return d;
}
static inline void *memcpy_(void *d, const void *s, size_t n) {
    char *dp = d; const char *sp = s; while (n--) *dp++ = *sp++; return d;
}
static inline char *strcpy_(char *d, const char *s) {
    char *r = d; while ((*d++ = *s++)); return r;
}
static inline char *strcat_(char *d, const char *s) {
    char *r = d; while (*d) d++; while ((*d++ = *s++)); return r;
}
static inline char *strncpy_(char *d, const char *s, size_t n) {
    size_t i; for (i = 0; i < n && s[i]; i++) d[i] = s[i]; for (; i < n; i++) d[i] = '\0'; return d;
}

/* bool support (freestanding C may not have stdbool.h). */
#ifndef bool
#define bool _Bool
#define true 1
#define false 0
#endif

/* -------- Output -------- */
static inline void puts_(const char *s) { syscall3(SYS_WRITE, 1, (long)s, (long)strlen_(s)); }
static inline void putc_(char c) { syscall3(SYS_WRITE, 1, (long)&c, 1); }
static inline void flush_(void) { syscall0(SYS_FLUSH); }
static inline void putu(unsigned long v) {
    char buf[24]; int i = 0;
    if (v == 0) { putc_('0'); return; }
    while (v > 0) { buf[i++] = '0' + (v % 10); v /= 10; }
    while (i > 0) putc_(buf[--i]);
}
static inline void puti(long v) {
    if (v < 0) { putc_('-'); v = -v; }
    putu((unsigned long)v);
}
static inline void putx(unsigned long v) {
    static const char hex[] = "0123456789abcdef";
    char buf[32]; int i = 0;
    if (v == 0) { putc_('0'); return; }
    while (v > 0) { buf[i++] = hex[v & 0xF]; v >>= 4; }
    while (i > 0) putc_(buf[--i]);
}

/* -------- Higher-level wrappers -------- */

static inline long write_(int fd, const void *buf, size_t n) {
    return syscall3(SYS_WRITE, fd, (long)buf, (long)n);
}
static inline long read_(int fd, void *buf, size_t n) {
    return syscall3(SYS_READ, fd, (long)buf, (long)n);
}
static inline int open_(const char *path, int flags, int mode) {
    return (int)syscall3(SYS_OPEN, (long)path, flags, mode);
}
static inline int close_(int fd) {
    return (int)syscall1(SYS_CLOSE, fd);
}
static inline long lseek_(int fd, long off, int whence) {
    return syscall3(SYS_LSEEK, fd, off, whence);
}
static inline int dup_(int fd) { return (int)syscall1(SYS_DUP, fd); }
static inline int dup2_(int a, int b) { return (int)syscall2(SYS_DUP2, a, b); }
static inline int pipe_(int fds[2]) { return (int)syscall1(SYS_PIPE, (long)fds); }
static inline void exit_(int code) { syscall1(SYS_EXIT, code); for(;;); }
static inline long getpid_(void) { return syscall0(SYS_GETPID); }
static inline long getppid_(void) { return syscall0(SYS_GETPPID); }
static inline void yield_(void) { syscall0(SYS_YIELD); }
static inline int fork_(void) { return (int)syscall0(SYS_FORK); }
static inline int exec_(const char *path, char *const argv[]) {
    return (int)syscall2(SYS_EXEC, (long)path, (long)argv);
}
static inline int waitpid_(int pid, int *status, int options) {
    return (int)syscall3(SYS_WAITPID, pid, (long)status, options);
}
static inline int wait_(int *status) { return waitpid_(-1, status, 0); }
static inline int mkdir_(const char *path) { return (int)syscall1(SYS_MKDIR, (long)path); }
static inline int unlink_(const char *path) { return (int)syscall1(SYS_UNLINK, (long)path); }
static inline int chdir_(const char *path) { return (int)syscall1(SYS_CHDIR, (long)path); }
static inline long getcwd_(char *buf, size_t sz) { return syscall2(SYS_GETCWD, (long)buf, (long)sz); }
static inline int readdir_(const char *path, unsigned long idx, char *name, size_t nsz) {
    return (int)syscall4(SYS_READDIR, (long)path, (long)idx, (long)name, (long)nsz);
}
static inline int kill_(int pid, int sig) { return (int)syscall2(SYS_KILL, pid, sig); }
static inline long signal_(int sig, long handler) { return syscall2(SYS_SIGNAL, sig, handler); }
static inline int hostname_(char *buf, size_t sz) { return (int)syscall3(SYS_HOSTNAME, (long)buf, (long)sz, 0); }
static inline int sethostname_(const char *name) { return (int)syscall3(SYS_HOSTNAME, 0, 0, (long)name); }
static inline int env_get_(const char *name, char *out, size_t sz) { return (int)syscall3(SYS_ENV_GET, (long)name, (long)out, (long)sz); }
static inline int env_set_(const char *name, const char *value) { return (int)syscall2(SYS_ENV_SET, (long)name, (long)value); }
static inline long brk_(long addr) { return syscall1(SYS_BRK, addr); }
static inline long sbrk_(long inc) { return syscall1(SYS_SBRK, inc); }

/* stat buffer layout -- matches the kernel-side struct solum_stat. */
struct solum_stat {
    unsigned long st_dev;
    unsigned long st_ino;
    unsigned int  st_mode;
    unsigned int  st_nlink;
    unsigned int  st_uid;
    unsigned int  st_gid;
    unsigned long st_size;
    unsigned long st_atime;
    unsigned long st_mtime;
    unsigned long st_ctime;
    unsigned char st_type;
    unsigned char _pad[7];
};
static inline int stat_(const char *path, struct solum_stat *st) {
    return (int)syscall2(SYS_STAT, (long)path, (long)st);
}
static inline int fstat_(int fd, struct solum_stat *st) {
    return (int)syscall2(SYS_FSTAT, fd, (long)st);
}

struct solum_utsname {
    char sysname[32];
    char nodename[64];
    char release[64];
    char version[64];
    char machine[32];
};
static inline int uname_(struct solum_utsname *u) {
    return (int)syscall1(SYS_UNAME, (long)u);
}

struct solum_timeval { unsigned long tv_sec; unsigned long tv_usec; };
static inline long time_(void) { return syscall0(SYS_TIME); }
static inline int gettimeofday_(struct solum_timeval *tv) { return (int)syscall1(SYS_GETTIMEOFDAY, (long)tv); }

#endif /* SOLUM_USER_H */
