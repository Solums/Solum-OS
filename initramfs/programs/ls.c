/*
 * ls — list directory contents.
 * Usage: ls [path]
 */
#include "solum_user.h"
#include "solum_start.h"

#define MAX_NAME 256

int main(int argc, char **argv) {
    static char path[256];
    static char name[MAX_NAME];

    if (argc >= 2) {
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
    } else {
        long n = syscall2(SYS_GETCWD, (long)path, sizeof(path));
        if (n <= 0) { path[0] = '/'; path[1] = '\0'; }
    }

    int idx = 0;
    for (;;) {
        long type = syscall4(SYS_READDIR, (long)path, idx, (long)name, sizeof(name));
        if (type <= 0) break;
        if (type == 2) { puts_(name); puts_("/\n"); }
        else { puts_(name); puts_("\n"); }
        idx++;
    }
    flush_();
    return 0;
}
