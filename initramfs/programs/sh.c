/*
 * Solum OS Shell (sh) — interactive command interpreter.
 * Supports: command execution, cd, > redirect.
 */
#include "solum_user.h"
#include "solum_start.h"

#define MAX_LINE 256
#define MAX_PATH 320
#define MAX_ARGS 16

static char cwd[256] = "/";

static void update_cwd(void) {
    long n = syscall2(SYS_GETCWD, (long)cwd, sizeof(cwd));
    if (n < 0) { cwd[0] = '/'; cwd[1] = '\0'; }
}

static void show_prompt(void) {
    update_cwd();
    puts_(cwd);
    puts_(" % ");
    flush_();
}

static void build_path(const char *rel, char *out, size_t outsz) {
    if (rel[0] == '/') {
        size_t l = strlen_(rel);
        if (l >= outsz) l = outsz - 1;
        memcpy_(out, rel, l);
        out[l] = '\0';
    } else {
        long n = syscall2(SYS_GETCWD, (long)out, outsz);
        if (n <= 0) { out[0] = '/'; out[1] = '\0'; n = 1; }
        size_t cl = (size_t)n;
        if (cl > 0 && out[cl - 1] != '/') {
            if (cl < outsz - 1) out[cl++] = '/';
        }
        size_t al = strlen_(rel);
        if (cl + al >= outsz) al = outsz - 1 - cl;
        memcpy_(out + cl, rel, al);
        out[cl + al] = '\0';
    }
}

static long try_exec(const char *cmd, char **args, int nargs) {
    static char path[MAX_PATH];
    static const char *argv[MAX_ARGS + 2];

    int argc = 0;
    argv[argc++] = cmd;
    for (int i = 0; i < nargs && argc < MAX_ARGS + 1; i++) {
        argv[argc++] = args[i];
    }
    argv[argc] = NULL;

    static const char * const search_paths[] = {
        "/System/Tool/",
        "/Application/",
        NULL,
    };
    for (int i = 0; search_paths[i]; i++) {
        const char *prefix = search_paths[i];
        size_t plen = strlen_(prefix);
        size_t clen = strlen_(cmd);
        if (plen + clen >= sizeof(path)) continue;
        memcpy_(path, prefix, plen);
        memcpy_(path + plen, cmd, clen + 1);
        long ret = syscall4(SYS_EXEC, (long)path, (long)argv, 0, 0);
        if (ret >= 0) return ret;
    }
    return -1;
}

static int readline(char *buf, int max) {
    int len = 0;
    for (;;) {
        char c;
        long n = syscall3(SYS_READ, 0, (long)&c, 1);
        if (n <= 0) continue;

        if (c == '\r' || c == '\n') {
            putc_('\n');
            flush_();
            break;
        }
        if (c == 0x08 || c == 0x7F) {
            if (len > 0) {
                len--;
                putc_('\b');
                putc_(' ');
                putc_('\b');
                flush_();
            }
            continue;
        }
        if (c >= 0x20 && c < 0x7F && len < max - 1) {
            buf[len++] = c;
            putc_(c);
            flush_();
        }
    }
    buf[len] = '\0';
    return len;
}

int main(int argc, char **argv) {
    (void)argc; (void)argv;

    puts_("\n========================================\n");
    puts_("  Solum OS Shell\n");
    puts_("  Type 'help' for commands.\n");
    puts_("========================================\n\n");
    flush_();

    syscall1(SYS_CHDIR, (long)"/");

    char line[MAX_LINE];
    for (;;) {
        show_prompt();

        int len = readline(line, sizeof(line));
        if (len == 0) continue;

        /* Check for output redirect: "cmd args > file" */
        char *redirect_file = NULL;
        char *gt = (char *)strchr_(line, '>');
        if (gt) {
            *gt = '\0';
            redirect_file = gt + 1;
            while (*redirect_file == ' ') redirect_file++;
            size_t rlen = strlen_(redirect_file);
            while (rlen > 0 && redirect_file[rlen - 1] == ' ') {
                redirect_file[--rlen] = '\0';
            }
        }

        /* Parse command and args. */
        char *cmd = line;
        char *args[MAX_ARGS];
        int nargs = 0;
        char *sp = (char *)strchr_(line, ' ');
        if (sp) {
            *sp = '\0';
            char *p = sp + 1;
            while (*p && nargs < MAX_ARGS) {
                while (*p == ' ') p++;
                if (!*p) break;
                args[nargs++] = p;
                while (*p && *p != ' ') p++;
                if (*p) { *p = '\0'; p++; }
            }
        }

        if (strcmp_(cmd, "exit") == 0 || strcmp_(cmd, "quit") == 0) {
            puts_("Goodbye!\n");
            flush_();
            syscall1(SYS_EXIT, 0);
        } else if (strcmp_(cmd, "cd") == 0) {
            if (nargs > 0) {
                long r = syscall1(SYS_CHDIR, (long)args[0]);
                if (r < 0) { puts_("cd: cannot change to "); puts_(args[0]); puts_("\n"); }
            } else {
                syscall1(SYS_CHDIR, (long)"/");
            }
        } else if (strcmp_(cmd, "help") == 0) {
            puts_("External programs (in /System/Tool/):\n");
            puts_("  ls [path]     list directory\n");
            puts_("  cat <file>    print file\n");
            puts_("  echo <text>   print text\n");
            puts_("  touch <file>  create file\n");
            puts_("  clear         clear screen\n");
            puts_("\nBuilt-in commands:\n");
            puts_("  cd <path>     change directory\n");
            puts_("  help          show this help\n");
            puts_("  exit          quit shell\n");
            puts_("\nRedirect: echo hello > file.txt\n");
        } else {
            int saved_stdout = -1;
            if (redirect_file && *redirect_file) {
                static char rpath[256];
                build_path(redirect_file, rpath, sizeof(rpath));
                long fd = syscall3(SYS_OPEN, (long)rpath, O_WRONLY | O_CREAT, 0644);
                if (fd >= 0) {
                    saved_stdout = 4;
                    syscall2(SYS_DUP2, 1, saved_stdout);
                    syscall2(SYS_DUP2, fd, 1);
                    syscall1(SYS_CLOSE, fd);
                }
            }

            long ret = try_exec(cmd, args, nargs);
            if (ret < 0) {
                puts_(cmd);
                puts_(": command not found\n");
            }

            if (saved_stdout >= 0) {
                syscall2(SYS_DUP2, saved_stdout, 1);
                syscall1(SYS_CLOSE, saved_stdout);
            }
        }
        flush_();
    }
    return 0;
}
