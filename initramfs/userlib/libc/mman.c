#include <sys/mman.h>
#include <stdlib.h>
#include "../solum_syscall.h"
void *mmap(void *addr, size_t len, int prot, int flags, int fd, off_t off) {
    (void)addr; (void)prot; (void)flags; (void)fd; (void)off;
    /* Simple: allocate from heap. */
    void *p = malloc(len);
    return p ? p : MAP_FAILED;
}
int munmap(void *addr, size_t len) {
    (void)addr; (void)len;
    return 0;
}
