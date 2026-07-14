/* kill - send signal to a process */
#include "solum_user.h"
#include "solum_start.h"

static int parse_sig(const char *s) {
    if (s[0] == '-' || s[0] == '+') s++;
    /* Named signals. */
    if (strcmp_(s, "HUP") == 0)   return SIGHUP;
    if (strcmp_(s, "INT") == 0)   return SIGINT;
    if (strcmp_(s, "QUIT") == 0)  return SIGQUIT;
    if (strcmp_(s, "KILL") == 0)  return SIGKILL;
    if (strcmp_(s, "TERM") == 0)  return SIGTERM;
    if (strcmp_(s, "STOP") == 0)  return SIGSTOP;
    if (strcmp_(s, "CONT") == 0)  return SIGCONT;
    if (strcmp_(s, "USR1") == 0)  return SIGUSR1;
    if (strcmp_(s, "USR2") == 0)  return SIGUSR2;
    if (strcmp_(s, "ALRM") == 0)  return SIGALRM;
    if (strcmp_(s, "CHLD") == 0)  return SIGCHLD;
    /* Numeric. */
    int v = 0;
    while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); s++; }
    return v;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        puts_("usage: kill [-SIGNAL] PID...\n");
        puts_("default signal: TERM\n");
        flush_();
        return 1;
    }
    int sig = SIGTERM;
    int first = 1;
    if (argv[1][0] == '-' && !(argv[1][1] >= '0' && argv[1][1] <= '9')) {
        sig = parse_sig(argv[1]);
        first = 2;
    } else if (argv[1][0] == '-') {
        sig = parse_sig(argv[1]);
        first = 2;
    }
    if (first >= argc) {
        puts_("kill: no pid specified\n");
        flush_();
        return 1;
    }
    int rc = 0;
    for (int i = first; i < argc; i++) {
        int pid = 0;
        for (const char *p = argv[i]; *p >= '0' && *p <= '9'; p++) pid = pid * 10 + (*p - '0');
        if (pid == 0) {
            puts_("kill: invalid pid '");
            puts_(argv[i]);
            puts_("'\n");
            rc = 1;
            continue;
        }
        if (kill_(pid, sig) < 0) {
            puts_("kill: failed to signal ");
            puti(pid);
            putc_('\n');
            rc = 1;
        }
    }
    flush_();
    return rc;
}
