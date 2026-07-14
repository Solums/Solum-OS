/* date - print current time (in seconds since boot, no RTC) */
#include "solum_user.h"
#include "solum_start.h"

int main(int argc, char **argv) {
    (void)argc; (void)argv;
    long t = time_();
    puts_("epoch (boot seconds): ");
    puti(t);
    putc_('\n');
    /* Also show ticks for diagnosis. */
    struct solum_timeval tv;
    gettimeofday_(&tv);
    puts_("ticks: sec=");
    putu(tv.tv_sec);
    puts_(" usec=");
    putu(tv.tv_usec);
    putc_('\n');
    flush_();
    return 0;
}
