/* stdlib.h — standard library functions */
#ifndef _STDLIB_H
#define _STDLIB_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1

#define RAND_MAX 32767

/* Memory allocation */
void *malloc(size_t size);
void  free(void *ptr);
void *calloc(size_t nmemb, size_t size);
void *realloc(void *ptr, size_t size);

/* Process control */
void  exit(int status) __attribute__((noreturn));
void  abort(void) __attribute__((noreturn));
int   atexit(void (*func)(void));
char *getenv(const char *name);
int   system(const char *command);

/* Integer conversion */
int       atoi(const char *s);
long      atol(const char *s);
long long atoll(const char *s);
long      strtol(const char *s, char **endp, int base);
unsigned long strtoul(const char *s, char **endp, int base);

/* String conversion */
double atof(const char *s);
double strtod(const char *s, char **endp);

/* Random */
int   rand(void);
void  srand(unsigned int seed);

/* Sorting */
void  qsort(void *base, size_t nmemb, size_t size,
           int (*compar)(const void *, const void *));

/* Search */
void *bsearch(const void *key, const void *base, size_t nmemb, size_t size,
              int (*compar)(const void *, const void *));

/* Absolute value */
int   abs(int j);
long  labs(long j);

/* Div/mod */
typedef struct { int quot; int rem; } div_t;
typedef struct { long quot; long rem; } ldiv_t;
div_t  div(int numer, int denom);
ldiv_t ldiv(long numer, long denom);

#ifdef __cplusplus
}
#endif

#endif /* _STDLIB_H */
unsigned long long strtoull(const char *s, char **endp, int base);
char *realpath(const char *path, char *resolved);
