/* libc/signal.c — signal handling stubs.
 * signal() and raise() are also declared in <unistd.h> and implemented
 * in unistd.c; here we only provide sigaction, mprotect, and environ. */
#include <signal.h>
#include <stdlib.h>
#include "../solum_syscall.h"

int mprotect(void *addr, size_t len, int prot) {
    (void)addr; (void)len; (void)prot;
    return 0;  /* stub */
}

static char *_environ_dummy[1] = { NULL };
char **environ = _environ_dummy;

int sigaction(int sig, const struct sigaction *act, struct sigaction *oldact) {
    (void)sig; (void)act; (void)oldact;
    return 0;  /* stub */
}
