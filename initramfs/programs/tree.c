/*
 * tree - print the process tree (parent/child relationships) by
 * scanning /System/Process/<pid>/status files.
 *
 * Unique to Solum OS -- visualises the parent/child hierarchy that
 * the kernel tracks via task_t.parent.
 */
#include "solum_user.h"
#include "solum_start.h"

#define MAX_PIDS 64

struct proc_entry {
    unsigned long pid;
    unsigned long ppid;
    char name[32];
    char state[16];
};

static int field_value(const char *text, const char *key, char *out, size_t outsz) {
    size_t kl = strlen_(key);
    const char *p = text;
    while (*p) {
        const char *nl = p;
        while (*nl && *nl != '\n') nl++;
        if ((size_t)(nl - p) > kl && strncmp_(p, key, kl) == 0 && p[kl] == ':') {
            const char *v = p + kl + 1;
            while (*v == ' ' || *v == '\t') v++;
            size_t vl = 0;
            while (v[vl] && v[vl] != '\n' && vl < outsz - 1) { out[vl] = v[vl]; vl++; }
            out[vl] = '\0';
            return 0;
        }
        if (*nl) p = nl + 1; else break;
    }
    out[0] = '\0';
    return -1;
}

static int read_status(unsigned long pid, struct proc_entry *e) {
    char path[80];
    char num[20]; int nl = 0;
    unsigned long v = pid;
    if (v == 0) { num[nl++] = '0'; }
    while (v > 0) { num[nl++] = '0' + (v % 10); v /= 10; }
    char *p = path;
    strcpy_(p, "/System/Process/"); p += strlen_("/System/Process/");
    while (nl > 0) *p++ = num[--nl];
    strcpy_(p, "/status");

    int fd = open_(path, O_RDONLY, 0);
    if (fd < 0) return -1;
    char buf[512];
    long n = read_(fd, buf, sizeof(buf) - 1);
    close_(fd);
    if (n < 0) return -1;
    buf[n] = '\0';

    char pid_s[32], ppid_s[32], name_s[64], state_s[32];
    field_value(buf, "Pid", pid_s, sizeof(pid_s));
    field_value(buf, "PPid", ppid_s, sizeof(ppid_s));
    field_value(buf, "Name", name_s, sizeof(name_s));
    field_value(buf, "State", state_s, sizeof(state_s));

    e->pid = 0; e->ppid = 0;
    for (const char *q = pid_s; *q >= '0' && *q <= '9'; q++) e->pid = e->pid * 10 + (*q - '0');
    for (const char *q = ppid_s; *q >= '0' && *q <= '9'; q++) e->ppid = e->ppid * 10 + (*q - '0');
    /* Copy name (truncate). */
    int k = 0; for (const char *q = name_s; *q && k < (int)sizeof(e->name) - 1; q++) e->name[k++] = *q;
    e->name[k] = '\0';
    k = 0; for (const char *q = state_s; *q && k < (int)sizeof(e->state) - 1; q++) e->state[k++] = *q;
    e->state[k] = '\0';
    return 0;
}

static struct proc_entry procs[MAX_PIDS];
static int proc_count = 0;

static void collect_procs(void) {
    for (unsigned long i = 0; ; i++) {
        char name[32];
        int t = readdir_("/System/Process", i, name, sizeof(name));
        if (t <= 0) break;
        if (name[0] < '0' || name[0] > '9') continue;
        unsigned long pid = 0;
        for (const char *q = name; *q >= '0' && *q <= '9'; q++) pid = pid * 10 + (*q - '0');
        if (proc_count >= MAX_PIDS) break;
        if (read_status(pid, &procs[proc_count]) == 0) {
            proc_count++;
        }
    }
}

static void print_tree(unsigned long ppid, int depth) {
    for (int i = 0; i < proc_count; i++) {
        /* Skip self-reference: the idle task (PID 0) has ppid=0,
         * which would match itself as a child of PID 0 and cause
         * infinite recursion. */
        if (procs[i].pid == procs[i].ppid) continue;
        if (procs[i].ppid == ppid) {
            /* Indent. */
            for (int d = 0; d < depth; d++) {
                if (d == depth - 1) puts_("+- ");
                else puts_("   ");
            }
            /* Print: pid [state] name */
            putu(procs[i].pid);
            puts_(" [");
            puts_(procs[i].state);
            puts_("] ");
            puts_(procs[i].name);
            putc_('\n');
            /* Recurse into children. */
            print_tree(procs[i].pid, depth + 1);
        }
    }
}

int main(int argc, char **argv) {
    (void)argc; (void)argv;
    collect_procs();
    puts_("Process tree (rooted at idle, PID 0):\n");
    puts_("--------------------------------------\n");
    /* The idle task (PID 0) is the root. */
    puts_("0 [RUNNING] idle\n");
    print_tree(0, 1);
    /* Also show orphans (parent not in our set). */
    puts_("\nOrphaned processes (parent not found):\n");
    for (int i = 0; i < proc_count; i++) {
        if (procs[i].ppid == 0) continue;  /* already under idle */
        int found = 0;
        for (int j = 0; j < proc_count; j++) {
            if (procs[j].pid == procs[i].ppid) { found = 1; break; }
        }
        if (!found) {
            putu(procs[i].pid);
            puts_(" [");
            puts_(procs[i].state);
            puts_("] ");
            puts_(procs[i].name);
            puts_(" (ppid=");
            putu(procs[i].ppid);
            puts_(")\n");
        }
    }
    flush_();
    return 0;
}
