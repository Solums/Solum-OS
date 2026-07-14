/* semaphore.h — stub for tinycc (Solum OS is single-threaded). */
#ifndef _SEMAPHORE_H
#define _SEMAPHORE_H

#include <errno.h>

typedef int sem_t;

static inline int sem_init(sem_t *sem, int pshared, unsigned int value) {
    (void)sem; (void)pshared; (void)value;
    return 0;
}
static inline int sem_wait(sem_t *sem) { (void)sem; return 0; }
static inline int sem_post(sem_t *sem) { (void)sem; return 0; }
static inline int sem_destroy(sem_t *sem) { (void)sem; return 0; }
static inline int sem_trywait(sem_t *sem) { (void)sem; return 0; }

#endif /* _SEMAPHORE_H */
