/*
 * echo — print arguments to stdout.
 * Usage: echo [text...]
 */
#include "solum_user.h"
#include "solum_start.h"

int main(int argc, char **argv) {
    for (int i = 1; i < argc; i++) {
        if (i > 1) putc_(' ');
        puts_(argv[i]);
    }
    putc_('\n');
    flush_();
    return 0;
}
