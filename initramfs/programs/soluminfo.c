/*
 * soluminfo - neofetch-style system information for Solum OS.
 *
 * Reads /System/Process/self/status, /System/Process/meminfo, uname, and
 * the kernel version string to print a stylised banner + table.
 *
 * Unique to Solum OS -- no equivalent in stock Linux.
 */
#include "solum_user.h"
#include "solum_start.h"

static void pad_to(const char *s, int width) {
    puts_(s);
    int l = 0;
    for (const char *p = s; *p; p++) l++;
    while (l < width) { putc_(' '); l++; }
}

static long read_file(const char *path, char *buf, size_t bufsz) {
    int fd = open_(path, O_RDONLY, 0);
    if (fd < 0) { buf[0] = '\0'; return -1; }
    long n = read_(fd, buf, bufsz - 1);
    close_(fd);
    if (n < 0) n = 0;
    buf[n] = '\0';
    /* Trim trailing newline. */
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r')) buf[--n] = '\0';
    return n;
}

/* Find "Key: Value\n" in `text`, copy value (trimmed) to out. */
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
    return -1;
}

static void print_field(const char *label, const char *value) {
    puts_("\033[36m");
    pad_to(label, 12);
    puts_("\033[0m: ");
    puts_(value);
    putc_('\n');
}

int main(int argc, char **argv) {
    (void)argc; (void)argv;

    struct solum_utsname u;
    if (uname_(&u) < 0) {
        puts_("soluminfo: uname failed\n");
        flush_();
        return 1;
    }

    /* The Solum OS logo (ASCII art). */
    static const char *logo[] = {
        "   ____        _              ___  ____  ",
        "  / __ \\ _____(_)  ____ _____/ _ \\/ ___/ ",
        " / /_/ // ___/ /  / __ `/ ___/ , _/ __/  ",
        "/ ____// /  / /  / /_/ / /  / /| / /___  ",
        "\\/     /_/  /_/   \\__,_/_/  /_/ |_/____/  ",
        NULL
    };

    /* Read the self/status file. */
    char status[1024];
    status[0] = '\0';
    read_file("/System/Process/self/status", status, sizeof(status));

    char pid[32] = "?", ppid[32] = "?", name[64] = "?", state[32] = "?", cwd[256] = "?";
    field_value(status, "Pid", pid, sizeof(pid));
    field_value(status, "PPid", ppid, sizeof(ppid));
    field_value(status, "Name", name, sizeof(name));
    field_value(status, "State", state, sizeof(state));
    field_value(status, "Cwd", cwd, sizeof(cwd));

    /* Read meminfo. */
    char meminfo[512];
    meminfo[0] = '\0';
    /* /System/Process/meminfo is the procfs meminfo (page counts).
     * /System/Process/meminfo may not exist yet -- we try both. */
    if (read_file("/System/Process/meminfo", meminfo, sizeof(meminfo)) < 0) {
        read_file("/System/Process/meminfo", meminfo, sizeof(meminfo));
    }

    /* Print logo + info side by side. */
    puts_("\n");
    for (int i = 0; logo[i]; i++) {
        puts_("\033[36m");
        puts_(logo[i]);
        puts_("\033[0m");
        if (i == 0) { puts_("  "); print_field("OS", u.sysname); }
        else if (i == 1) { puts_("  "); print_field("Host", u.machine); }
        else if (i == 2) { puts_("  "); print_field("Kernel", u.release); }
        else if (i == 3) { puts_("  "); print_field("Build", u.version); }
        else if (i == 4) { puts_("  "); print_field("Hostname", u.nodename); }
    }
    puts_("\n");

    print_field("Shell PID", pid);
    print_field("Parent PID", ppid);
    print_field("Shell", name);
    print_field("State", state);
    print_field("Cwd", cwd);

    /* Memory info (multiline). */
    if (meminfo[0]) {
        puts_("\033[36mMemory      \033[0m:\n");
        char *p = meminfo;
        while (*p) {
            char *nl = strchr_mut_(p, '\n');
            if (nl) *nl = '\0';
            puts_("    ");
            puts_(p);
            putc_('\n');
            if (nl) p = nl + 1; else break;
        }
    }

    /* Uptime. */
    char up[64];
    if (read_file("/System/Process/uptime", up, sizeof(up)) >= 0) {
        print_field("Uptime", up);
        puts_("    (ticks since boot)\n");
    }

    /* Top-level directory listing of /. */
    puts_("\n\033[36mFilesystem  \033[0m:\n");
    for (unsigned long i = 0; i < 8; i++) {
        char nm[64];
        int t = readdir_("/", i, nm, sizeof(nm));
        if (t <= 0) break;
        puts_("    ");
        if (t == 2) { puts_("\033[34m"); puts_(nm); puts_("/\033[0m\n"); }
        else { puts_(nm); putc_('\n'); }
    }

    puts_("\n");
    flush_();
    return 0;
}
