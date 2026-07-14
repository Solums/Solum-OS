/* libc/unistd.c — POSIX system calls */
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/stat.h>
#include "../solum_syscall.h"
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

int close(int fd) { return sys_close(fd); }
ssize_t read(int fd, void *buf, size_t n) { return sys_read(fd, buf, n); }
ssize_t write(int fd, const void *buf, size_t n) { return sys_write(fd, buf, n); }
off_t lseek(int fd, off_t off, int w) { return sys_lseek(fd, off, w); }
int unlink(const char *p) { return sys_unlink(p); }
int rmdir(const char *p) { return sys_unlink(p); }

int chdir(const char *p) { return sys_chdir(p); }
char *getcwd(char *buf, size_t s) {
    long r = sys_getcwd(buf, s);
    return r < 0 ? NULL : buf;
}

pid_t fork(void) { return sys_fork(); }
int execv(const char *path, char *const argv[]) { return sys_exec(path, argv); }
int execvp(const char *file, char *const argv[]) {
    /* Search PATH. */
    static char path_buf[1024];
    const char *path_env = getenv("PATH");
    if (!path_env) path_env = "/System/Tool";
    if (strchr(file, '/')) return sys_exec(file, argv);
    const char *p = path_env;
    while (*p) {
        const char *colon = strchr(p, ':');
        size_t len = colon ? (size_t)(colon - p) : strlen(p);
        if (len > 0 && len < sizeof(path_buf) - strlen(file) - 2) {
            memcpy(path_buf, p, len);
            path_buf[len] = '/';
            strcpy(path_buf + len + 1, file);
            int r = sys_exec(path_buf, argv);
            if (r >= 0) return r;
        }
        if (!colon) break;
        p = colon + 1;
    }
    return -1;
}
int execve(const char *path, char *const argv[], char *const envp[]) {
    (void)envp;
    return sys_exec(path, argv);
}

void _exit(int status) { sys_exit(status); for(;;); }
pid_t getpid(void) { return (pid_t)sys_getpid(); }
pid_t getppid(void) { return (pid_t)__sc0(SYS_GETPPID); }
pid_t wait(int *st) { return waitpid(-1, st, 0); }
pid_t waitpid(pid_t pid, int *st, int opt) { return sys_waitpid(pid, st, opt); }

int kill(pid_t pid, int sig) { return (int)__sc2(SYS_KILL, pid, sig); }
void (*signal(int sig, void (*func)(int)))(int) {
    return (void (*)(int))__sc2(SYS_SIGNAL, sig, (long)func);
}

int pipe(int f[2]) { return sys_pipe(f); }
int dup(int fd) { return (int)__sc1(SYS_DUP, fd); }
int dup2(int a, int b) { return sys_dup2(a, b); }

unsigned int sleep(unsigned int sec) {
    /* Coarse sleep: yield 100 times per second. */
    long ticks = (long)sec * 100;
    for (long i = 0; i < ticks; i++) __sc0(SYS_YIELD);
    return 0;
}
int usleep(unsigned int usec) {
    long ticks = (long)(usec / 10000);
    for (long i = 0; i < ticks; i++) __sc0(SYS_YIELD);
    return 0;
}

int isatty(int fd) {
    (void)fd;
    return 1;  /* everything is a tty for now */
}

long sysconf(int name) {
    switch (name) {
        case _SC_PAGESIZE: return 4096;
        case _SC_OPEN_MAX: return 16;
        default: return -1;
    }
}

/* open with variadic mode */
int open(const char *path, int flags, ...) {
    int mode = 0644;
    if (flags & O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        mode = va_arg(ap, int);
        va_end(ap);
    }
    return sys_open(path, flags, mode);
}

int creat(const char *path, int mode) {
    return sys_open(path, O_WRONLY | O_CREAT | O_TRUNC, mode);
}

int truncate(const char *path, off_t length) {
    (void)path; (void)length;
    errno = ENOSYS;
    return -1;
}

/* getenv helper for unistd (also in stdlib) */
extern char *getenv(const char *);
