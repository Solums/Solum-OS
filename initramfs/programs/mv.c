/* mv - move/rename file (copy + delete; no rename syscall yet) */
#include "solum_user.h"
#include "solum_start.h"

int main(int argc, char **argv) {
    if (argc != 3) {
        puts_("usage: mv SRC DST\n");
        flush_();
        return 1;
    }
    int fd = open_(argv[1], O_RDONLY, 0);
    if (fd < 0) {
        puts_("mv: cannot open '");
        puts_(argv[1]);
        puts_("'\n");
        flush_();
        return 1;
    }
    int out = open_(argv[2], O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (out < 0) {
        puts_("mv: cannot create '");
        puts_(argv[2]);
        puts_("'\n");
        close_(fd);
        flush_();
        return 1;
    }
    char buf[4096];
    long n;
    int rc = 0;
    while ((n = read_(fd, buf, sizeof(buf))) > 0) {
        long off = 0;
        while (off < n) {
            long w = write_(out, buf + off, n - off);
            if (w <= 0) { rc = 1; goto done; }
            off += w;
        }
    }
    close_(fd); close_(out);
    fd = -1; out = -1;
    unlink_(argv[1]);
done:
    if (fd >= 0) close_(fd);
    if (out >= 0) close_(out);
    flush_();
    return rc;
}
