/* wc - count lines, words, bytes of stdin or files */
#include "solum_user.h"
#include "solum_start.h"

static void wc_fd(int fd, const char *name) {
    unsigned long lines = 0, words = 0, bytes = 0;
    int in_word = 0;
    char buf[4096];
    long n;
    while ((n = read_(fd, buf, sizeof(buf))) > 0) {
        bytes += (unsigned long)n;
        for (long i = 0; i < n; i++) {
            if (buf[i] == '\n') lines++;
            if (buf[i] == ' ' || buf[i] == '\n' || buf[i] == '\t' || buf[i] == '\r') {
                in_word = 0;
            } else if (!in_word) {
                in_word = 1;
                words++;
            }
        }
    }
    putu(lines);
    putc_(' ');
    putu(words);
    putc_(' ');
    putu(bytes);
    if (name) { putc_(' '); puts_(name); }
    putc_('\n');
}

int main(int argc, char **argv) {
    if (argc < 2) {
        wc_fd(0, NULL);
        flush_();
        return 0;
    }
    for (int i = 1; i < argc; i++) {
        int fd = open_(argv[i], O_RDONLY, 0);
        if (fd < 0) {
            puts_("wc: cannot open '");
            puts_(argv[i]);
            puts_("'\n");
            continue;
        }
        wc_fd(fd, argv[i]);
        close_(fd);
    }
    flush_();
    return 0;
}
