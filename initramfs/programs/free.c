/* free - show memory info from /System/Process/meminfo (procfs) */
#include "solum_user.h"
#include "solum_start.h"

int main(int argc, char **argv) {
    (void)argc; (void)argv;
    int fd = open_("/System/Process/meminfo", O_RDONLY, 0);
    if (fd < 0) {
        puts_("free: /System/Process/meminfo not available\n");
        flush_();
        return 1;
    }
    char buf[1024];
    long n = read_(fd, buf, sizeof(buf) - 1);
    close_(fd);
    if (n <= 0) {
        puts_("free: cannot read meminfo\n");
        flush_();
        return 1;
    }
    buf[n] = '\0';
    puts_(buf);
    flush_();
    return 0;
}
