/* head - print first N lines of stdin or a file */
#include "solum_user.h"
#include "solum_start.h"

int main(int argc, char **argv) {
    long n = 10;
    const char *path = NULL;
    for (int i = 1; i < argc; i++) {
        if (strcmp_(argv[i], "-n") == 0 && i + 1 < argc) {
            n = 0;
            for (const char *p = argv[i + 1]; *p >= '0' && *p <= '9'; p++) n = n * 10 + (*p - '0');
            i++;
        } else if (argv[i][0] == '-' && argv[i][1] >= '0' && argv[i][1] <= '9') {
            n = 0;
            for (const char *p = argv[i] + 1; *p >= '0' && *p <= '9'; p++) n = n * 10 + (*p - '0');
        } else {
            path = argv[i];
        }
    }
    int fd = 0;
    if (path) {
        fd = open_(path, O_RDONLY, 0);
        if (fd < 0) {
            puts_("head: cannot open '");
            puts_(path);
            puts_("'\n");
            flush_();
            return 1;
        }
    }
    char buf[4096];
    long lines = 0;
    long got;
    while (lines < n && (got = read_(fd, buf, sizeof(buf))) > 0) {
        for (long i = 0; i < got && lines < n; i++) {
            write_(1, &buf[i], 1);
            if (buf[i] == '\n') lines++;
        }
    }
    if (fd) close_(fd);
    flush_();
    return 0;
}
