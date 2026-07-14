/* libc/time.c — time functions */
#include <time.h>
#include "../solum_syscall.h"

time_t time(time_t *t) {
    long v = __sc0(SYS_TIME);
    if (t) *t = v;
    return v;
}

int gettimeofday(struct timeval *tv, void *tz) {
    (void)tz;
    if (tv) {
        extern long __sc0(long n);
        long ticks = __sc0(28);  /* SYS_TIME */
        tv->tv_sec = ticks / 100;
        tv->tv_usec = (ticks % 100) * 10000;
    }
    return 0;
}

clock_t clock(void) {
    return (clock_t)__sc0(SYS_TIME);
}

static struct tm _tm_buf;
struct tm *gmtime(const time_t *t) {
    (void)t;
    /* Minimal: no RTC, return epoch. */
    _tm_buf.tm_year = 70;
    _tm_buf.tm_mon = 0;
    _tm_buf.tm_mday = 1;
    return &_tm_buf;
}

struct tm *localtime(const time_t *t) { return gmtime(t); }

time_t mktime(struct tm *tm) {
    (void)tm;
    return 0;
}

static char _time_buf[26];
char *asctime(const struct tm *tm) {
    (void)tm;
    return _time_buf;
}

char *ctime(const time_t *t) {
    (void)t;
    return _time_buf;
}

size_t strftime(char *s, size_t max, const char *fmt, const struct tm *tm) {
    (void)fmt; (void)tm;
    if (max > 0) s[0] = '\0';
    return 0;
}

double difftime(time_t t1, time_t t0) {
    return (double)(t1 - t0);
}
