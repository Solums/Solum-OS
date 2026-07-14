/* pwd - print working directory */
#include "solum_user.h"
#include "solum_start.h"

int main(int argc, char **argv) {
    (void)argc; (void)argv;
    char buf[256];
    long n = getcwd_(buf, sizeof(buf));
    if (n < 0) {
        puts_("pwd: getcwd failed\n");
        flush_();
        return 1;
    }
    puts_(buf);
    putc_('\n');
    flush_();
    return 0;
}
