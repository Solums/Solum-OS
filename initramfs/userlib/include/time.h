/* time.h — time types and functions */
#ifndef _TIME_H
#define _TIME_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef long time_t;
typedef long suseconds_t;
typedef long clock_t;

#define CLOCKS_PER_SEC 100

struct timeval {
    time_t      tv_sec;
    suseconds_t tv_usec;
};

struct timezone {
    int tz_minuteswest;
    int tz_dsttime;
};

struct tm {
    int tm_sec;
    int tm_min;
    int tm_hour;
    int tm_mday;
    int tm_mon;
    int tm_year;
    int tm_wday;
    int tm_yday;
    int tm_isdst;
};

time_t time(time_t *t);
int    gettimeofday(struct timeval *tv, void *tz);
clock_t clock(void);

struct tm *gmtime(const time_t *timep);
struct tm *localtime(const time_t *timep);
time_t     mktime(struct tm *tm);
char      *asctime(const struct tm *tm);
char      *ctime(const time_t *timep);
size_t     strftime(char *s, size_t max, const char *fmt, const struct tm *tm);

double difftime(time_t t1, time_t t0);

#ifdef __cplusplus
}
#endif

#endif /* _TIME_H */
