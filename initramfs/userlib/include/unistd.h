/* unistd.h — POSIX standard symbolic constants and types */
#ifndef _UNISTD_H
#define _UNISTD_H

#include <sys/types.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define STDIN_FILENO  0
#define STDOUT_FILENO 1
#define STDERR_FILENO 2

/* File operations */
int     close(int fd);
ssize_t read(int fd, void *buf, size_t count);
ssize_t write(int fd, const void *buf, size_t count);
off_t   lseek(int fd, off_t offset, int whence);
int     unlink(const char *path);
int     rmdir(const char *path);
int     truncate(const char *path, off_t length);

/* Directory operations */
int     chdir(const char *path);
char   *getcwd(char *buf, size_t size);

/* Process operations */
pid_t   fork(void);
int     execv(const char *path, char *const argv[]);
int     execvp(const char *file, char *const argv[]);
int     execve(const char *path, char *const argv[], char *const envp[]);
void    _exit(int status) __attribute__((noreturn));
pid_t   getpid(void);
pid_t   getppid(void);
pid_t   wait(int *status);
pid_t   waitpid(pid_t pid, int *status, int options);

#define WNOHANG   1
#define WUNTRACED 2

/* Signals */
#define SIGHUP    1
#define SIGINT    2
#define SIGQUIT   3
#define SIGILL    4
#define SIGTRAP   5
#define SIGABRT   6
#define SIGFPE    8
#define SIGKILL   9
#define SIGUSR1   10
#define SIGSEGV   11
#define SIGUSR2   12
#define SIGPIPE   13
#define SIGALRM   14
#define SIGTERM   15
#define SIGCHLD   17
#define SIGCONT   18
#define SIGSTOP   19

#define SIG_DFL ((void (*)(int))0)
#define SIG_IGN ((void (*)(int))1)

int     kill(pid_t pid, int sig);
void  (*signal(int sig, void (*func)(int)))(int);

/* Pipe */
int     pipe(int pipefd[2]);

/* Dup */
int     dup(int oldfd);
int     dup2(int oldfd, int newfd);

/* Sleep */
unsigned int sleep(unsigned int seconds);
int         usleep(unsigned int usec);

/* Misc */
int     isatty(int fd);
long    sysconf(int name);

#define _SC_PAGESIZE    1
#define _SC_OPEN_MAX    2

#ifdef __cplusplus
}
#endif

#endif /* _UNISTD_H */
extern char **environ;
