/*
 * touch — create an empty file.
 * Usage: touch <file>
 */
#include "solum_user.h"
#include "solum_start.h"

int main(int argc, char **argv) {
    if (argc < 2) {
        puts_("touch: usage: touch <file>\n");
        flush_();
        return 1;
    }
    static char path[256];
    if (argv[1][0] == '/') {
        size_t l = strlen_(argv[1]);
        if (l >= sizeof(path)) l = sizeof(path) - 1;
        memcpy_(path, argv[1], l);
        path[l] = '\0';
    } else {
        long n = syscall2(SYS_GETCWD, (long)path, sizeof(path));
        if (n <= 0) { path[0] = '/'; path[1] = '\0'; n = 1; }
        size_t cl = (size_t)n;
        if (cl > 0 && path[cl - 1] != '/') path[cl++] = '/';
        size_t al = strlen_(argv[1]);
        if (cl + al >= sizeof(path)) al = sizeof(path) - 1 - cl;
        memcpy_(path + cl, argv[1], al);
        path[cl + al] = '\0';
    }

    long fd = syscall3(SYS_OPEN, (long)path, O_WRONLY | O_CREAT, 0644);
    if (fd < 0) {
        puts_("touch: cannot create "); puts_(path); puts_("\n");
    } else {
        syscall1(SYS_CLOSE, fd);
    }
    flush_();
    return 0;
}
