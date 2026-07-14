/* libc/stdio.c — standard I/O implementation */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include "../solum_syscall.h"

/* FILE struct: holds fd, buffer, and state. */
struct _FILE {
    int      fd;
    int      flags;      /* mode flags */
    int      eof;
    int      error;
    size_t   buf_pos;    /* read/write position in buffer */
    size_t   buf_len;    /* valid data length in buffer */
    char     buf[BUFSIZ];
};

#define FFLAG_READ   1
#define FFLAG_WRITE  2
#define FFLAG_EOF    4
#define FFLAG_DIRTY  8   /* buffer has unwritten data (for write mode) */

static struct _FILE _stdin  = { .fd = 0, .flags = FFLAG_READ };
static struct _FILE _stdout = { .fd = 1, .flags = FFLAG_WRITE };
static struct _FILE _stderr = { .fd = 2, .flags = FFLAG_WRITE };

FILE *stdin  = &_stdin;
FILE *stdout = &_stdout;
FILE *stderr = &_stderr;

/* Static FILE pool for fopen. */
#define FILE_POOL_SIZE 256
static struct _FILE _file_pool[FILE_POOL_SIZE];
static int _file_pool_used[FILE_POOL_SIZE] = {0};

static FILE *file_alloc(void) {
    for (int i = 0; i < FILE_POOL_SIZE; i++) {
        if (!_file_pool_used[i]) {
            _file_pool_used[i] = 1;
            memset(&_file_pool[i], 0, sizeof(struct _FILE));
            return &_file_pool[i];
        }
    }
    return NULL;
}

static void file_free(FILE *f) {
    for (int i = 0; i < FILE_POOL_SIZE; i++) {
        if (&_file_pool[i] == f) {
            _file_pool_used[i] = 0;
            return;
        }
    }
}

FILE *fopen(const char *path, const char *mode) {
    int flags = 0;
    int has_plus = strchr(mode, '+') != NULL;
    switch (mode[0]) {
        case 'r': flags = has_plus ? O_RDWR : O_RDONLY; break;
        case 'w': flags = (has_plus ? O_RDWR : O_WRONLY) | O_CREAT | O_TRUNC; break;
        case 'a': flags = (has_plus ? O_RDWR : O_WRONLY) | O_CREAT | O_APPEND; break;
        default: errno = EINVAL; return NULL;
    }
    int fd = sys_open(path, flags, 0644);
    if (fd < 0) { errno = ENOENT; return NULL; }
    FILE *f = file_alloc();
    if (!f) { sys_close(fd); errno = EMFILE; return NULL; }
    f->fd = fd;
    f->flags = FFLAG_READ | FFLAG_WRITE;  /* simplified */
    if (mode[0] == 'r' && !has_plus) f->flags = FFLAG_READ;
    if ((mode[0] == 'w' || mode[0] == 'a') && !has_plus) f->flags = FFLAG_WRITE;
    return f;
}

FILE *fdopen(int fd, const char *mode) {
    (void)mode;
    FILE *f = file_alloc();
    if (!f) { errno = EMFILE; return NULL; }
    f->fd = fd;
    f->flags = FFLAG_READ | FFLAG_WRITE;
    return f;
}

FILE *freopen(const char *path, const char *mode, FILE *stream) {
    if (stream) fclose(stream);
    return fopen(path, mode);
}

int fclose(FILE *f) {
    if (!f) return EOF;
    fflush(f);
    int r = sys_close(f->fd);
    if (f != stdin && f != stdout && f != stderr) file_free(f);
    return r < 0 ? EOF : 0;
}

int fflush(FILE *f) {
    if (!f) {
        fflush(stdout);
        fflush(stderr);
        return 0;
    }
    if ((f->flags & FFLAG_DIRTY) && f->buf_pos > 0) {
        long n = sys_write(f->fd, f->buf, f->buf_pos);
        if (n < 0) { f->error = 1; return EOF; }
        f->buf_pos = 0;
        f->flags &= ~FFLAG_DIRTY;
    }
    return 0;
}

/* -------- output -------- */

static int out_char(FILE *f, char c) {
    if (f->buf_pos >= BUFSIZ) {
        if (fflush(f) == EOF) return EOF;
    }
    f->buf[f->buf_pos++] = c;
    f->flags |= FFLAG_DIRTY;
    if (c == '\n' && f == stderr) fflush(f);  /* line-buffered for stderr */
    return (unsigned char)c;
}

int fputc(int c, FILE *f) {
    return out_char(f, (char)c);
}

int putc(int c, FILE *f) { return fputc(c, f); }

int putchar(int c) { return fputc(c, stdout); }

int fputs(const char *s, FILE *f) {
    while (*s) { if (fputc(*s, f) == EOF) return EOF; s++; }
    return 0;
}

int puts(const char *s) {
    if (fputs(s, stdout) == EOF) return EOF;
    return fputc('\n', stdout) == EOF ? EOF : 0;
}

size_t fwrite(const void *ptr, size_t size, size_t nmemb, FILE *f) {
    size_t total = size * nmemb;
    const char *p = ptr;
    for (size_t i = 0; i < total; i++) {
        if (out_char(f, p[i]) == EOF) return i / size;
    }
    return nmemb;
}

/* -------- input -------- */

static int fill_buffer(FILE *f) {
    if (f->buf_pos >= f->buf_len) {
        long n = sys_read(f->fd, f->buf, BUFSIZ);
        if (n <= 0) { f->eof = (n == 0); f->error = (n < 0); f->buf_len = 0; f->buf_pos = 0; return 0; }
        f->buf_len = (size_t)n;
        f->buf_pos = 0;
    }
    return 1;
}

int fgetc(FILE *f) {
    if (!fill_buffer(f)) return EOF;
    return (unsigned char)f->buf[f->buf_pos++];
}

int getc(FILE *f) { return fgetc(f); }
int getchar(void) { return fgetc(stdin); }

char *fgets(char *s, int size, FILE *f) {
    int i;
    for (i = 0; i < size - 1; i++) {
        int c = fgetc(f);
        if (c == EOF) { if (i == 0) return NULL; break; }
        s[i] = (char)c;
        if (c == '\n') { i++; break; }
    }
    s[i] = '\0';
    return s;
}

size_t fread(void *ptr, size_t size, size_t nmemb, FILE *f) {
    char *p = ptr;
    size_t total = size * nmemb;
    size_t i;
    for (i = 0; i < total; i++) {
        int c = fgetc(f);
        if (c == EOF) return i / size;
        p[i] = (char)c;
    }
    return nmemb;
}

/* -------- seeking -------- */
int fseek(FILE *f, long offset, int whence) {
    fflush(f);
    f->buf_pos = f->buf_len = 0;
    f->eof = 0;
    long r = sys_lseek(f->fd, offset, whence);
    return r < 0 ? -1 : 0;
}

long ftell(FILE *f) {
    fflush(f);
    long pos = sys_lseek(f->fd, 0, SEEK_CUR);
    if (pos < 0) return -1;
    /* Adjust for buffered-but-unread data. */
    if (f->flags & FFLAG_READ)
        return pos - (long)(f->buf_len - f->buf_pos);
    return pos + (long)f->buf_pos;
}

int fseeko(FILE *f, long long offset, int whence) { return fseek(f, (long)offset, whence); }
long long ftello(FILE *f) { return ftell(f); }
void rewind(FILE *f) { fseek(f, 0, SEEK_SET); f->error = 0; }
int fgetpos(FILE *f, long *pos) { long p = ftell(f); if (p < 0) return -1; *pos = p; return 0; }
int fsetpos(FILE *f, const long *pos) { return fseek(f, *pos, SEEK_SET); }

/* -------- error handling -------- */
void clearerr(FILE *f) { f->eof = 0; f->error = 0; }
int feof(FILE *f) { return f->eof; }
int ferror(FILE *f) { return f->error; }

void perror(const char *s) {
    if (s && *s) { fputs(s, stderr); fputs(": ", stderr); }
    fputs(strerror(errno), stderr);
    fputc('\n', stderr);
}

int fileno(FILE *f) { return f->fd; }

int remove(const char *path) { return sys_unlink(path); }
int rename(const char *oldp, const char *newp) {
    (void)oldp; (void)newp; errno = ENOSYS; return -1;
}

char *tmpnam(char *s) { (void)s; return NULL; }
FILE *tmpfile(void) { return NULL; }

/* -------- formatted output (printf family) -------- */

static int output_str(FILE *f, const char *s, size_t len) {
    for (size_t i = 0; i < len; i++) {
        if (out_char(f, s[i]) == EOF) return -1;
    }
    return (int)len;
}

static int format_int(FILE *f, unsigned long val, int base, int upper,
                      int min_width, int precision, char pad) {
    char buf[32];
    int len = 0;
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    if (val == 0) buf[len++] = '0';
    while (val > 0 && len < (int)sizeof(buf)) {
        buf[len++] = digits[val % base];
        val /= base;
    }
    /* Reverse. */
    for (int i = 0; i < len / 2; i++) { char t = buf[i]; buf[i] = buf[len-1-i]; buf[len-1-i] = t; }
    /* Precision: minimum digits. */
    while (len < precision) { /* prepend zeros */ }
    /* Width padding. */
    int pad_count = min_width - len;
    while (pad_count-- > 0) { if (out_char(f, pad) == EOF) return -1; }
    return output_str(f, buf, len);
}

static int format_float(FILE *f, double val, int precision) {
    if (val < 0) { if (out_char(f, '-') == EOF) return -1; val = -val; }
    long ipart = (long)val;
    double fpart = val - (double)ipart;
    /* Print integer part. */
    if (ipart == 0) { if (out_char(f, '0') == EOF) return -1; }
    else {
        char buf[20]; int len = 0;
        while (ipart > 0) { buf[len++] = '0' + (ipart % 10); ipart /= 10; }
        for (int i = 0; i < len / 2; i++) { char t = buf[i]; buf[i] = buf[len-1-i]; buf[len-1-i] = t; }
        if (output_str(f, buf, len) < 0) return -1;
    }
    /* Print fractional part. */
    if (precision > 0) {
        if (out_char(f, '.') == EOF) return -1;
        for (int i = 0; i < precision; i++) {
            fpart *= 10;
            int d = (int)fpart;
            if (out_char(f, '0' + d) == EOF) return -1;
            fpart -= d;
        }
    }
    return 0;
}

int vfprintf(FILE *f, const char *fmt, va_list ap) {
    int count = 0;
    while (*fmt) {
        if (*fmt != '%') { if (out_char(f, *fmt++) == EOF) return -1; count++; continue; }
        fmt++;
        /* Skip flags (-, 0, +, space, #). */
        int left_align = 0, zero_pad = 0;
        while (*fmt == '-' || *fmt == '0' || *fmt == '+' || *fmt == ' ' || *fmt == '#') {
            if (*fmt == '-') left_align = 1;
            if (*fmt == '0') zero_pad = 1;
            fmt++;
        }
        /* Width. */
        int width = 0;
        while (*fmt >= '0' && *fmt <= '9') { width = width * 10 + (*fmt - '0'); fmt++; }
        /* Precision. */
        int precision = -1;
        if (*fmt == '.') {
            fmt++;
            precision = 0;
            while (*fmt >= '0' && *fmt <= '9') { precision = precision * 10 + (*fmt - '0'); fmt++; }
        }
        /* Length (l, ll, h, etc.) — skip. */
        int is_long = 0, is_long_long = 0;
        while (*fmt == 'l') { if (is_long) is_long_long = 1; is_long = 1; fmt++; }
        if (*fmt == 'h') { fmt++; if (*fmt == 'h') fmt++; }
        if (*fmt == 'z') fmt++;

        char pad = (zero_pad && !left_align) ? '0' : ' ';

        switch (*fmt) {
            case 'd': case 'i': {
                long v = is_long_long ? va_arg(ap, long long) : (is_long ? va_arg(ap, long) : va_arg(ap, int));
                if (v < 0) { if (out_char(f, '-') == EOF) return -1; count++; v = -v; }
                int n = format_int(f, (unsigned long)v, 10, 0, width - (v < 0 ? 1 : 0), precision, pad);
                if (n < 0) return -1; count += n;
                break;
            }
            case 'u': {
                unsigned long v = is_long_long ? va_arg(ap, unsigned long long) : (is_long ? va_arg(ap, unsigned long) : va_arg(ap, unsigned int));
                int n = format_int(f, v, 10, 0, width, precision, pad);
                if (n < 0) return -1; count += n;
                break;
            }
            case 'x': case 'X': {
                unsigned long v = is_long_long ? va_arg(ap, unsigned long long) : (is_long ? va_arg(ap, unsigned long) : va_arg(ap, unsigned int));
                int n = format_int(f, v, 16, *fmt == 'X', width, precision, pad);
                if (n < 0) return -1; count += n;
                break;
            }
            case 'o': {
                unsigned long v = is_long_long ? va_arg(ap, unsigned long long) : (is_long ? va_arg(ap, unsigned long) : va_arg(ap, unsigned int));
                int n = format_int(f, v, 8, 0, width, precision, pad);
                if (n < 0) return -1; count += n;
                break;
            }
            case 'c': {
                char c = (char)va_arg(ap, int);
                if (out_char(f, c) == EOF) return -1; count++;
                break;
            }
            case 's': {
                const char *s = va_arg(ap, const char *);
                if (!s) s = "(null)";
                size_t slen = strlen(s);
                if (precision >= 0 && (size_t)precision < slen) slen = precision;
                int pad_count = width - (int)slen;
                if (!left_align) while (pad_count-- > 0) { if (out_char(f, ' ') == EOF) return -1; count++; }
                if (output_str(f, s, slen) < 0) return -1; count += slen;
                if (left_align) while (pad_count-- > 0) { if (out_char(f, ' ') == EOF) return -1; count++; }
                break;
            }
            case 'p': {
                void *p = va_arg(ap, void *);
                if (out_char(f, '0') == EOF) return -1; count++;
                if (out_char(f, 'x') == EOF) return -1; count++;
                int n = format_int(f, (unsigned long)p, 16, 0, 0, -1, '0');
                if (n < 0) return -1; count += n;
                break;
            }
            case 'f': case 'F': {
                double v = va_arg(ap, double);
                int n = format_float(f, v, precision >= 0 ? precision : 6);
                if (n < 0) return -1; count += n;
                break;
            }
            case '%': { if (out_char(f, '%') == EOF) return -1; count++; break; }
            case '\0': return count;
            default: { if (out_char(f, '%') == EOF) return -1; count++; if (out_char(f, *fmt) == EOF) return -1; count++; break; }
        }
        fmt++;
    }
    return count;
}

int printf(const char *fmt, ...) { va_list ap; va_start(ap, fmt); int r = vfprintf(stdout, fmt, ap); va_end(ap); return r; }
int fprintf(FILE *f, const char *fmt, ...) { va_list ap; va_start(ap, fmt); int r = vfprintf(f, fmt, ap); va_end(ap); return r; }
int sprintf(char *buf, const char *fmt, ...) { va_list ap; va_start(ap, fmt); int r = vsnprintf(buf, (size_t)-1, fmt, ap); va_end(ap); return r; }
int snprintf(char *buf, size_t size, const char *fmt, ...) { va_list ap; va_start(ap, fmt); int r = vsnprintf(buf, size, fmt, ap); va_end(ap); return r; }
int vprintf(const char *fmt, va_list ap) { return vfprintf(stdout, fmt, ap); }
int vsprintf(char *buf, const char *fmt, va_list ap) { return vsnprintf(buf, (size_t)-1, fmt, ap); }

/* vsnprintf: write to a string buffer. */
int vsnprintf(char *buf, size_t size, const char *fmt, va_list ap) {
    /* Use a temporary FILE that writes to the string. */
    struct _FILE tmp;
    memset(&tmp, 0, sizeof(tmp));
    tmp.fd = -1;  /* marker: string output */
    /* We'll use a different approach: capture output to buf directly. */
    size_t pos = 0;
    while (*fmt && (size == (size_t)-1 || pos < size - 1)) {
        if (*fmt != '%') { buf[pos++] = *fmt++; continue; }
        fmt++;
        int left_align = 0, zero_pad = 0;
        while (*fmt == '-' || *fmt == '0' || *fmt == '+' || *fmt == ' ' || *fmt == '#') {
            if (*fmt == '-') left_align = 1;
            if (*fmt == '0') zero_pad = 1;
            fmt++;
        }
        int width = 0;
        while (*fmt >= '0' && *fmt <= '9') { width = width * 10 + (*fmt - '0'); fmt++; }
        int precision = -1;
        if (*fmt == '.') { fmt++; precision = 0; while (*fmt >= '0' && *fmt <= '9') { precision = precision * 10 + (*fmt - '0'); fmt++; } }
        int is_long = 0, is_long_long = 0;
        while (*fmt == 'l') { if (is_long) is_long_long = 1; is_long = 1; fmt++; }
        if (*fmt == 'h') { fmt++; if (*fmt == 'h') fmt++; }
        if (*fmt == 'z') fmt++;

        char tmpbuf[32];
        int tlen = 0;

        switch (*fmt) {
            case 'd': case 'i': {
                long v = is_long_long ? va_arg(ap, long long) : (is_long ? va_arg(ap, long) : va_arg(ap, int));
                unsigned long uv = v < 0 ? -(unsigned long)v : (unsigned long)v;
                if (v < 0 && pos < size - 1) buf[pos++] = '-';
                if (uv == 0) tmpbuf[tlen++] = '0';
                while (uv > 0) { tmpbuf[tlen++] = '0' + (uv % 10); uv /= 10; }
                break;
            }
            case 'u': {
                unsigned long v = is_long_long ? va_arg(ap, unsigned long long) : (is_long ? va_arg(ap, unsigned long) : va_arg(ap, unsigned int));
                if (v == 0) tmpbuf[tlen++] = '0';
                while (v > 0) { tmpbuf[tlen++] = '0' + (v % 10); v /= 10; }
                break;
            }
            case 'x': case 'X': {
                unsigned long v = is_long_long ? va_arg(ap, unsigned long long) : (is_long ? va_arg(ap, unsigned long) : va_arg(ap, unsigned int));
                const char *d = *fmt == 'X' ? "0123456789ABCDEF" : "0123456789abcdef";
                if (v == 0) tmpbuf[tlen++] = '0';
                while (v > 0) { tmpbuf[tlen++] = d[v % 16]; v /= 16; }
                break;
            }
            case 'o': {
                unsigned long v = is_long_long ? va_arg(ap, unsigned long long) : (is_long ? va_arg(ap, unsigned long) : va_arg(ap, unsigned int));
                if (v == 0) tmpbuf[tlen++] = '0';
                while (v > 0) { tmpbuf[tlen++] = '0' + (v % 8); v /= 8; }
                break;
            }
            case 'c': { char c = (char)va_arg(ap, int); if (pos < size - 1) buf[pos++] = c; break; }
            case 's': {
                const char *s = va_arg(ap, const char *);
                if (!s) s = "(null)";
                size_t slen = strlen(s);
                if (precision >= 0 && (size_t)precision < slen) slen = precision;
                int pad = width - (int)slen;
                if (!left_align) while (pad-- > 0 && pos < size - 1) buf[pos++] = ' ';
                for (size_t i = 0; i < slen && pos < size - 1; i++) buf[pos++] = s[i];
                if (left_align) while (pad-- > 0 && pos < size - 1) buf[pos++] = ' ';
                break;
            }
            case 'p': {
                void *p = va_arg(ap, void *);
                if (pos < size - 1) buf[pos++] = '0';
                if (pos < size - 1) buf[pos++] = 'x';
                unsigned long v = (unsigned long)p;
                if (v == 0) tmpbuf[tlen++] = '0';
                while (v > 0) { tmpbuf[tlen++] = "0123456789abcdef"[v % 16]; v /= 16; }
                break;
            }
            case '%': { if (pos < size - 1) buf[pos++] = '%'; break; }
            default: { if (pos < size - 1) buf[pos++] = '%'; if (pos < size - 1) buf[pos++] = *fmt; break; }
        }

        /* Write reversed tmpbuf to output. */
        int pad = width - tlen;
        char padc = (zero_pad && !left_align) ? '0' : ' ';
        if (!left_align) while (pad-- > 0 && pos < size - 1) buf[pos++] = padc;
        for (int i = tlen - 1; i >= 0 && pos < size - 1; i--) buf[pos++] = tmpbuf[i];
        if (left_align) while (pad-- > 0 && pos < size - 1) buf[pos++] = ' ';

        if (*fmt) fmt++;
    }
    if (size > 0) buf[pos] = '\0';
    return (int)pos;
}

/* -------- scanf (minimal) -------- */
int vsscanf(const char *s, const char *fmt, va_list ap);

int scanf(const char *fmt, ...) { return 0; }
int fscanf(FILE *f, const char *fmt, ...) { return 0; }
int sscanf(const char *s, const char *fmt, ...) { return 0; }
