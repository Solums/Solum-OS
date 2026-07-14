/* libc/fcntl.c — file control */
#include <fcntl.h>
#include <stdarg.h>
#include "../solum_syscall.h"

int fcntl(int fd, int cmd, ...) {
    (void)fd; (void)cmd;
    return 0;  /* minimal stub */
}
