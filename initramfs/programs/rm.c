/* rm - remove file(s) */
#include "solum_user.h"
#include "solum_start.h"

static void usage(void) {
    puts_("usage: rm [-f] FILE...\n");
}

int main(int argc, char **argv) {
    int force = 0;
    int first = 1;

    /* Parse flags. */
    while (first < argc && argv[first][0] == '-') {
        if (strcmp_(argv[first], "-f") == 0) force = 1;
        else if (strcmp_(argv[first], "--") == 0) { first++; break; }
        else { usage(); return 1; }
        first++;
    }

    if (first >= argc) {
        usage();
        return 1;
    }

    int rc = 0;
    for (int i = first; i < argc; i++) {
        if (unlink_(argv[i]) < 0) {
            if (!force) {
                puts_("rm: cannot remove '");
                puts_(argv[i]);
                puts_("'\n");
                rc = 1;
            }
        }
    }
    flush_();
    return rc;
}
