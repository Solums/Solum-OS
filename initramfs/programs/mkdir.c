/* mkdir - create directory */
#include "solum_user.h"
#include "solum_start.h"

int main(int argc, char **argv) {
    if (argc < 2) {
        puts_("usage: mkdir DIR...\n");
        flush_();
        return 1;
    }
    int rc = 0;
    for (int i = 1; i < argc; i++) {
        if (mkdir_(argv[i]) < 0) {
            puts_("mkdir: cannot create '");
            puts_(argv[i]);
            puts_("'\n");
            rc = 1;
        }
    }
    flush_();
    return rc;
}
