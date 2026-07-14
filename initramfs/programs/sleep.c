/* sleep - pause for N seconds (uses yield loop, no real sleep syscall) */
#include "solum_user.h"
#include "solum_start.h"

int main(int argc, char **argv) {
    if (argc < 2) {
        puts_("usage: sleep SECONDS\n");
        flush_();
        return 1;
    }
    long sec = 0;
    for (const char *p = argv[1]; *p >= '0' && *p <= '9'; p++) sec = sec * 10 + (*p - '0');
    /* Coarse sleep: yield ~100 times per second (matches kernel tick rate). */
    long ticks = sec * 100;
    for (long i = 0; i < ticks; i++) {
        yield_();
    }
    return 0;
}
