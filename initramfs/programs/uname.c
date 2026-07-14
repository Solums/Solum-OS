/* uname - print system information */
#include "solum_user.h"
#include "solum_start.h"

int main(int argc, char **argv) {
    struct solum_utsname u;
    if (uname_(&u) < 0) {
        puts_("uname: failed\n");
        flush_();
        return 1;
    }

    int print_all = 0;
    if (argc > 1 && strcmp_(argv[1], "-a") == 0) print_all = 1;

    if (argc == 1 || print_all) {
        puts_(u.sysname);
        if (print_all) {
            putc_(' ');
            puts_(u.nodename);
            putc_(' ');
            puts_(u.release);
            putc_(' ');
            puts_(u.version);
            putc_(' ');
            puts_(u.machine);
        }
        putc_('\n');
    } else {
        for (int i = 1; i < argc; i++) {
            if (strcmp_(argv[i], "-s") == 0) { puts_(u.sysname); putc_('\n'); }
            else if (strcmp_(argv[i], "-n") == 0) { puts_(u.nodename); putc_('\n'); }
            else if (strcmp_(argv[i], "-r") == 0) { puts_(u.release); putc_('\n'); }
            else if (strcmp_(argv[i], "-v") == 0) { puts_(u.version); putc_('\n'); }
            else if (strcmp_(argv[i], "-m") == 0) { puts_(u.machine); putc_('\n'); }
        }
    }
    flush_();
    return 0;
}
