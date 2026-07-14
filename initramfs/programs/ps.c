/* ps - list processes by scanning /System/Process */
#include "solum_user.h"
#include "solum_start.h"

static void field_value(const char *text, const char *key, char *out, size_t outsz) {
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
            return;
        }
        if (*nl) p = nl + 1; else break;
    }
    out[0] = '\0';
}

static void print_padded_right(unsigned long v, int width) {
    char buf[20]; int l = 0;
    if (v == 0) buf[l++] = '0';
    while (v > 0) { buf[l++] = '0' + (v % 10); v /= 10; }
    while (l < width) putc_(' ');
    while (l > 0) putc_(buf[--l]);
}

static void print_padded_str(const char *s, int width) {
    puts_(s);
    int l = 0; for (const char *p = s; *p; p++) l++;
    while (l < width) { putc_(' '); l++; }
}

int main(int argc, char **argv) {
    (void)argc; (void)argv;
    puts_("  PID  PPID  STATE      NAME\n");
    for (unsigned long i = 0; ; i++) {
        char name[64];
        int t = readdir_("/System/Process", i, name, sizeof(name));
        if (t <= 0) break;
        /* Skip non-numeric entries (like "self"). */
        if (name[0] < '0' || name[0] > '9') continue;

        char path[160];
        strcpy_(path, "/System/Process/");
        strcat_(path, name);
        strcat_(path, "/status");
        int fd = open_(path, O_RDONLY, 0);
        if (fd < 0) continue;
        char status[512];
        long n = read_(fd, status, sizeof(status) - 1);
        close_(fd);
        if (n < 0) continue;
        status[n] = '\0';

        char pid_s[32], ppid_s[32], state_s[32], pname[64];
        field_value(status, "Pid", pid_s, sizeof(pid_s));
        field_value(status, "PPid", ppid_s, sizeof(ppid_s));
        field_value(status, "State", state_s, sizeof(state_s));
        field_value(status, "Name", pname, sizeof(pname));

        /* Parse pid/ppid as numbers for right-aligned printing. */
        unsigned long pid = 0, ppid = 0;
        for (const char *q = pid_s; *q >= '0' && *q <= '9'; q++) pid = pid * 10 + (*q - '0');
        for (const char *q = ppid_s; *q >= '0' && *q <= '9'; q++) ppid = ppid * 10 + (*q - '0');

        putc_(' ');
        print_padded_right(pid, 4);
        putc_(' ');
        print_padded_right(ppid, 4);
        puts_("  ");
        print_padded_str(state_s, 9);
        puts_(" ");
        puts_(pname);
        putc_('\n');
    }
    flush_();
    return 0;
}
