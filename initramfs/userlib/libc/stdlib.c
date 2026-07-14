/* libc/stdlib.c — standard library functions */
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <stdio.h>
#include "../solum_syscall.h"

int errno;

/* -------- atexit -------- */
#define ATEXIT_MAX 32
static void (*atexit_fns[ATEXIT_MAX])(void);
static int atexit_count = 0;

int atexit(void (*func)(void)) {
    if (atexit_count >= ATEXIT_MAX) return -1;
    atexit_fns[atexit_count++] = func;
    return 0;
}

void exit(int status) {
    while (atexit_count > 0) {
        atexit_count--;
        if (atexit_fns[atexit_count]) atexit_fns[atexit_count]();
    }
    fflush(NULL);
    sys_exit(status);
    for(;;);
}

void abort(void) {
    sys_exit(127);
    for(;;);
}

/* -------- malloc/free (simple bump allocator with brk) -------- */
static void *heap_start = NULL;
static void *heap_end = NULL;    /* next free address (bump pointer) */
static void *heap_limit = NULL;  /* end of mapped region (brk_cur) */

void *malloc(size_t size) {
    /* Align to 16 bytes. */
    size = (size + 15) & ~15;

    if (!heap_start) {
        /* First call: query current brk (set by ELF loader). */
        long initial = __sc1(SYS_SBRK, 0);
        if (initial <= 0) return NULL;
        heap_start = heap_end = (void *)initial;
        heap_limit = (void *)initial;  /* no pages mapped yet */
    }

    /* If the requested size won't fit in the current mapped region,
     * grow the heap via sbrk. Grow by at least 64KB to amortise
     * syscall overhead. */
    if ((char *)heap_end + size > (char *)heap_limit) {
        size_t need = (size_t)((char *)heap_end + size - (char *)heap_limit);
        size_t grow = need > 65536 ? need : 65536;
        /* Round up to page size. */
        grow = (grow + 4095) & ~4095;
        long old_brk = __sc1(SYS_SBRK, (long)grow);
        if (old_brk <= 0) return NULL;
        /* sbrk returns the OLD brk; the new brk is old_brk + grow.
         * The kernel has mapped [old_brk, old_brk + grow). */
        heap_limit = (void *)(old_brk + (long)grow);
    }

    void *p = heap_end;
    heap_end = (char *)heap_end + size;
    return p;
}

void free(void *ptr) {
    (void)ptr;  /* Bump allocator: free is a no-op. */
}

void *calloc(size_t nmemb, size_t size) {
    size_t total = nmemb * size;
    void *p = malloc(total);
    if (p) memset(p, 0, total);
    return p;
}

void *realloc(void *ptr, size_t size) {
    if (!ptr) return malloc(size);
    /* Bump allocator: allocate new, copy, leak old. */
    void *p = malloc(size);
    if (p && ptr) {
        /* We don't track old sizes; copy a reasonable amount. */
        memcpy(p, ptr, size);
    }
    return p;
}

/* -------- getenv -------- */
/* Wrapper for env_get syscall. */
static int sys_env_get_wrapper(const char *name, char *out, size_t outsz) {
    return (int)__sc3(SYS_ENV_GET, (long)name, (long)out, outsz);
}

char *getenv(const char *name) {
    static char buf[256];
    if (sys_env_get_wrapper(name, buf, sizeof(buf)) == 0)
        return buf;
    return NULL;
}

/* -------- integer conversion -------- */
int atoi(const char *s) {
    return (int)strtol(s, NULL, 10);
}

long atol(const char *s) {
    return strtol(s, NULL, 10);
}

long long atoll(const char *s) {
    return (long long)strtol(s, NULL, 10);
}

long strtol(const char *s, char **endp, int base) {
    long result = 0;
    int sign = 1;
    while (*s == ' ' || *s == '\t' || *s == '\n') s++;
    if (*s == '-') { sign = -1; s++; }
    else if (*s == '+') s++;
    if (base == 0) {
        if (*s == '0' && (s[1] == 'x' || s[1] == 'X')) { base = 16; s += 2; }
        else if (*s == '0') { base = 8; s++; }
        else base = 10;
    } else if (base == 16 && *s == '0' && (s[1] == 'x' || s[1] == 'X')) {
        s += 2;
    }
    while (*s) {
        int digit;
        if (*s >= '0' && *s <= '9') digit = *s - '0';
        else if (*s >= 'a' && *s <= 'z') digit = *s - 'a' + 10;
        else if (*s >= 'A' && *s <= 'Z') digit = *s - 'A' + 10;
        else break;
        if (digit >= base) break;
        result = result * base + digit;
        s++;
    }
    if (endp) *endp = (char *)s;
    return sign * result;
}

unsigned long strtoul(const char *s, char **endp, int base) {
    unsigned long result = 0;
    while (*s == ' ' || *s == '\t' || *s == '\n') s++;
    if (*s == '+') s++;
    if (base == 0) {
        if (*s == '0' && (s[1] == 'x' || s[1] == 'X')) { base = 16; s += 2; }
        else if (*s == '0') { base = 8; s++; }
        else base = 10;
    } else if (base == 16 && *s == '0' && (s[1] == 'x' || s[1] == 'X')) {
        s += 2;
    }
    while (*s) {
        int digit;
        if (*s >= '0' && *s <= '9') digit = *s - '0';
        else if (*s >= 'a' && *s <= 'z') digit = *s - 'a' + 10;
        else if (*s >= 'A' && *s <= 'Z') digit = *s - 'A' + 10;
        else break;
        if (digit >= base) break;
        result = result * base + digit;
        s++;
    }
    if (endp) *endp = (char *)s;
    return result;
}

double atof(const char *s) {
    return strtod(s, NULL);
}

double strtod(const char *s, char **endp) {
    double result = 0;
    int sign = 1;
    while (*s == ' ' || *s == '\t') s++;
    if (*s == '-') { sign = -1; s++; }
    else if (*s == '+') s++;
    while (*s >= '0' && *s <= '9') {
        result = result * 10 + (*s - '0');
        s++;
    }
    if (*s == '.') {
        s++;
        double frac = 0, div = 1;
        while (*s >= '0' && *s <= '9') {
            frac = frac * 10 + (*s - '0');
            div *= 10;
            s++;
        }
        result += frac / div;
    }
    if (*s == 'e' || *s == 'E') {
        s++;
        int esign = 1;
        if (*s == '-') { esign = -1; s++; }
        else if (*s == '+') s++;
        int exp = 0;
        while (*s >= '0' && *s <= '9') { exp = exp * 10 + (*s - '0'); s++; }
        double mul = 1;
        for (int i = 0; i < exp; i++) mul *= 10;
        if (esign < 0) result /= mul; else result *= mul;
    }
    if (endp) *endp = (char *)s;
    return sign * result;
}

/* -------- random -------- */
static unsigned int rand_seed = 1;
int rand(void) {
    rand_seed = rand_seed * 1103515245 + 12345;
    return (rand_seed >> 16) & RAND_MAX;
}
void srand(unsigned int seed) { rand_seed = seed; }

/* -------- qsort (simple insertion sort for small arrays) -------- */
void qsort(void *base, size_t nmemb, size_t size,
           int (*compar)(const void *, const void *)) {
    char *arr = base;
    char *tmp = malloc(size);
    for (size_t i = 1; i < nmemb; i++) {
        memcpy(tmp, arr + i * size, size);
        long j = (long)i - 1;
        while (j >= 0 && compar(arr + j * size, tmp) > 0) {
            memcpy(arr + (j + 1) * size, arr + j * size, size);
            j--;
        }
        memcpy(arr + (j + 1) * size, tmp, size);
    }
    free(tmp);
}

void *bsearch(const void *key, const void *base, size_t nmemb, size_t size,
              int (*compar)(const void *, const void *)) {
    const char *arr = base;
    size_t lo = 0, hi = nmemb;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        int c = compar(key, arr + mid * size);
        if (c == 0) return (void *)(arr + mid * size);
        if (c < 0) hi = mid;
        else lo = mid + 1;
    }
    return NULL;
}

/* -------- abs / div -------- */
int  abs(int j) { return j < 0 ? -j : j; }
long labs(long j) { return j < 0 ? -j : j; }

div_t div(int numer, int denom) {
    div_t r;
    r.quot = numer / denom;
    r.rem  = numer % denom;
    return r;
}

ldiv_t ldiv(long numer, long denom) {
    ldiv_t r;
    r.quot = numer / denom;
    r.rem  = numer % denom;
    return r;
}

int system(const char *command) {
    (void)command;
    return -1;  /* not implemented */
}

unsigned long long strtoull(const char *s, char **endp, int base) {
    unsigned long long result = 0;
    while (*s == ' ' || *s == '\t' || *s == '\n') s++;
    if (*s == '+') s++;
    if (base == 0) {
        if (*s == '0' && (s[1] == 'x' || s[1] == 'X')) { base = 16; s += 2; }
        else if (*s == '0') { base = 8; s++; }
        else base = 10;
    } else if (base == 16 && *s == '0' && (s[1] == 'x' || s[1] == 'X')) {
        s += 2;
    }
    while (*s) {
        int digit;
        if (*s >= '0' && *s <= '9') digit = *s - '0';
        else if (*s >= 'a' && *s <= 'z') digit = *s - 'a' + 10;
        else if (*s >= 'A' && *s <= 'Z') digit = *s - 'A' + 10;
        else break;
        if (digit >= base) break;
        result = result * base + digit;
        s++;
    }
    if (endp) *endp = (char *)s;
    return result;
}

char *realpath(const char *path, char *resolved) {
    if (!path) return NULL;
    if (!resolved) {
        resolved = malloc(1024);
        if (!resolved) return NULL;
    }
    /* Simple: just copy the path (no symlink resolution yet). */
    strcpy(resolved, path);
    return resolved;
}
float strtof(const char *s, char **endp) { return (float)strtod(s, endp); }
long double strtold(const char *s, char **endp) { return (long double)strtod(s, endp); }
