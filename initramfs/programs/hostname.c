/* hostname - print or set hostname */
#include "solum_user.h"
#include "solum_start.h"

int main(int argc, char **argv) {
    if (argc == 1) {
        char buf[64];
        if (hostname_(buf, sizeof(buf)) < 0) {
            puts_("hostname: error\n");
            flush_();
            return 1;
        }
        puts_(buf);
        putc_('\n');
    } else {
        if (sethostname_(argv[1]) < 0) {
            puts_("hostname: cannot set\n");
            flush_();
            return 1;
        }
    }
    flush_();
    return 0;
}
