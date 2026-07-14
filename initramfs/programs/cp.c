/* cp - copy file */
#include "solum_user.h"
#include "solum_start.h"

int main(int argc, char **argv) {
    if (argc != 3) {
        puts_("usage: cp SRC DST\n");
        flush_();
        return 1;
    }
    int fd = open_(argv[1], O_RDONLY, 0);
    if (fd < 0) {
        puts_("cp: cannot open '");
        puts_(argv[1]);
        puts_("'\n");
        flush_();
        return 1;
    }
    int out = open_(argv[2], O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (out < 0) {
        puts_("cp: cannot create '");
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
            if (w <= 0) {
                puts_("cp: write error\n");
                rc = 1;
                goto done;
            }
            off += w;
        }
    }
done:
    close_(fd);
    close_(out);
    flush_();
    return rc;
}
