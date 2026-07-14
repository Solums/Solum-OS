/* env - print or set environment variables */
#include "solum_user.h"
#include "solum_start.h"

int main(int argc, char **argv) {
    /* If called with NAME=VALUE args, set them. Otherwise iterate. */
    if (argc > 1) {
        for (int i = 1; i < argc; i++) {
            char *eq = strchr_mut_(argv[i], '=');
            if (eq) {
                *eq = '\0';
                env_set_(argv[i], eq + 1);
            } else {
                /* Print single var. */
                char val[256];
                if (env_get_(argv[i], val, sizeof(val)) == 0) {
                    puts_(argv[i]);
                    putc_('=');
                    puts_(val);
                    putc_('\n');
                }
            }
        }
        flush_();
        return 0;
    }
    /* No args -- print all. We don't have an env iterator yet, so we
     * probe a few common names. */
    static const char *common[] = {
        "PATH", "HOME", "USER", "SHELL", "TERM", "HOSTNAME", "PS1", NULL
    };
    for (int i = 0; common[i]; i++) {
        char val[256];
        if (env_get_(common[i], val, sizeof(val)) == 0) {
            puts_(common[i]);
            putc_('=');
            puts_(val);
            putc_('\n');
        }
    }
    flush_();
    return 0;
}
