/* rmdir - remove empty directory (uses unlink for now) */
#include "solum_user.h"
#include "solum_start.h"

int main(int argc, char **argv) {
    if (argc < 2) {
        puts_("usage: rmdir DIR...\n");
        flush_();
        return 1;
    }
    int rc = 0;
    for (int i = 1; i < argc; i++) {
        if (unlink_(argv[i]) < 0) {
            puts_("rmdir: failed to remove '");
            puts_(argv[i]);
            puts_("'\n");
            rc = 1;
        }
    }
    flush_();
    return rc;
}
