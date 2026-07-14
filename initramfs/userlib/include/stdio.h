/* stdio.h — standard I/O */
#ifndef _STDIO_H
#define _STDIO_H

#include <stddef.h>
#include <stdarg.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EOF         (-1)
#define BUFSIZ      8192
#define FILENAME_MAX 1024
#define FOPEN_MAX   16

#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

#define _IOFBF 0
#define _IOLBF 1
#define _IONBF 2

typedef struct _FILE FILE;

extern FILE *stdin;
extern FILE *stdout;
extern FILE *stderr;

/* File operations */
FILE  *fopen(const char *path, const char *mode);
FILE  *fdopen(int fd, const char *mode);
FILE  *freopen(const char *path, const char *mode, FILE *stream);
int    fclose(FILE *f);
int    fflush(FILE *f);

/* Reading */
int    fgetc(FILE *f);
int    getc(FILE *f);
int    getchar(void);
char  *fgets(char *s, int size, FILE *f);
size_t fread(void *ptr, size_t size, size_t nmemb, FILE *f);

/* Writing */
int    fputc(int c, FILE *f);
int    putc(int c, FILE *f);
int    putchar(int c);
int    fputs(const char *s, FILE *f);
int    puts(const char *s);
size_t fwrite(const void *ptr, size_t size, size_t nmemb, FILE *f);

/* Seeking */
int    fseek(FILE *f, long offset, int whence);
long   ftell(FILE *f);
int    fseeko(FILE *f, long long offset, int whence);
long long ftello(FILE *f);
void   rewind(FILE *f);
int    fgetpos(FILE *f, long *pos);
int    fsetpos(FILE *f, const long *pos);

/* Formatted output */
int    printf(const char *fmt, ...) __attribute__((format(printf,1,2)));
int    fprintf(FILE *f, const char *fmt, ...) __attribute__((format(printf,2,3)));
int    sprintf(char *buf, const char *fmt, ...) __attribute__((format(printf,2,3)));
int    snprintf(char *buf, size_t size, const char *fmt, ...) __attribute__((format(printf,3,4)));
int    vprintf(const char *fmt, va_list ap);
int    vfprintf(FILE *f, const char *fmt, va_list ap);
int    vsprintf(char *buf, const char *fmt, va_list ap);
int    vsnprintf(char *buf, size_t size, const char *fmt, va_list ap);

/* Formatted input */
int    scanf(const char *fmt, ...);
int    fscanf(FILE *f, const char *fmt, ...);
int    sscanf(const char *s, const char *fmt, ...);

/* Error handling */
void   clearerr(FILE *f);
int    feof(FILE *f);
int    ferror(FILE *f);
void   perror(const char *s);

/* File descriptor access */
int    fileno(FILE *f);

/* Temp files */
char  *tmpnam(char *s);
FILE  *tmpfile(void);

/* Misc */
int    remove(const char *path);
int    rename(const char *oldpath, const char *newpath);

#ifdef __cplusplus
}
#endif

#endif /* _STDIO_H */
