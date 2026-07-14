/* yes - print "y" (or arg) forever */
#include "solum_user.h"
#include "solum_start.h"

int main(int argc, char **argv) {
    const char *s = (argc > 1) ? argv[1] : "y";
    size_t l = strlen_(s);
    for (;;) {
        write_(1, s, l);
        write_(1, "\n", 1);
        yield_();
    }
    return 0;
}
