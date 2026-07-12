/*
 * Shared header for Solum OS user programs.
 * Provides syscall wrappers and basic libc functions.
 */

#ifndef SOLUM_USER_H
#define SOLUM_USER_H

typedef unsigned long size_t;
typedef long ssize_t;

#ifndef NULL
#define NULL ((void *)0)
#endif

/* Syscall numbers */
#define SYS_WRITE   1
#define SYS_READ    2
#define SYS_EXIT    3
#define SYS_GETPID  4
#define SYS_YIELD   5
#define SYS_OPEN    6
#define SYS_CLOSE   7
#define SYS_FLUSH   17
#define SYS_EXEC    18
#define SYS_GETCWD  19
#define SYS_CHDIR   20
#define SYS_READDIR 21
#define SYS_MKDIR   22
#define SYS_DUP2    23

/* Open flags */
#define O_RDONLY  0
#define O_WRONLY  1
#define O_RDWR    2
#define O_CREAT   0x100

/* Seek whence */
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

/* Syscall wrappers */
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

/* String functions */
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
static inline void *memset_(void *d, int c, size_t n) {
    char *p = d; while (n--) *p++ = c; return d;
}
static inline void *memcpy_(void *d, const void *s, size_t n) {
    char *dp = d; const char *sp = s; while (n--) *dp++ = *sp++; return d;
}

/* Output */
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

#endif /* SOLUM_USER_H */
