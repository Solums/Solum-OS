/*
 * Solum OS Shell (sh) -- interactive command interpreter with
 * pipes, env vars, multi-command, and SolumScript support.
 *
 * Features:
 *   - External command execution via exec
 *   - Built-in: cd, pwd, exit, help, export, set, echo (built-in fallback)
 *   - Pipes: cmd1 | cmd2 | cmd3
 *   - Output redirect: cmd > file, cmd >> file
 *   - Input redirect: cmd < file
 *   - Command separator: cmd1 ; cmd2
 *   - Env var expansion: $NAME in command line
 *   - SolumScript (.solum files): see help script
 */
#include "solum_user.h"
#include "solum_start.h"

#define MAX_LINE    4096
#define MAX_PATH    1024
#define MAX_ARGS    64
#define MAX_STAGES  32    /* max pipeline stages */

static char cwd[256] = "/";

/* -------- small helpers -------- */

static void update_cwd(void) {
    long n = getcwd_(cwd, sizeof(cwd));
    if (n < 0) { cwd[0] = '/'; cwd[1] = '\0'; }
}

/* Visible width of the last-printed prompt (excludes ANSI escape codes).
 * Used by redraw_line to position the cursor correctly. */
static int prompt_visible_width = 0;

/* Print the prompt. Also updates prompt_visible_width.
 * The hostname is read dynamically from the kernel (which reads
 * /System/Config/HostName), so it's never hardcoded. */
static void print_prompt_internal(void) {
    update_cwd();
    /* Read hostname and user from env (set at shell startup). */
    char host[64];
    if (hostname_(host, sizeof(host)) < 0 || !host[0]) {
        strcpy_(host, "solum");
    }
    char user[32];
    if (env_get_("USER", user, sizeof(user)) < 0) {
        strcpy_(user, "root");
    }
    /* Color: green user@host, blue path. */
    puts_("\033[32m");
    puts_(user);
    putc_('@');
    puts_(host);
    puts_("\033[0m:");
    puts_("\033[34m");
    puts_(cwd);
    puts_("\033[0m");
    puts_(" % ");
    /* Visible chars: user + "@" + host + ":" + cwd + " % " */
    prompt_visible_width = (int)(strlen_(user) + 1 + strlen_(host) + 1 + strlen_(cwd) + strlen_(" % "));
}

static void show_prompt(void) {
    print_prompt_internal();
    flush_();
}

static void build_path(const char *rel, char *out, size_t outsz) {
    if (rel[0] == '/') {
        size_t l = strlen_(rel);
        if (l >= outsz) l = outsz - 1;
        memcpy_(out, rel, l);
        out[l] = '\0';
    } else {
        long n = getcwd_(out, outsz);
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

/* Expand $VAR tokens in `in` into `out`. Unknown vars expand to empty. */
static void expand_vars(const char *in, char *out, size_t outsz) {
    size_t o = 0;
    for (size_t i = 0; in[i] && o + 1 < outsz; ) {
        if (in[i] == '$' && in[i + 1] && (in[i + 1] == '_' || (in[i + 1] >= 'A' && in[i + 1] <= 'Z') || (in[i + 1] >= 'a' && in[i + 1] <= 'z'))) {
            char name[64];
            size_t nl = 0;
            i++;
            while (in[i] && (in[i] == '_' || (in[i] >= 'A' && in[i] <= 'Z') || (in[i] >= 'a' && in[i] <= 'z') || (in[i] >= '0' && in[i] <= '9')) && nl < sizeof(name) - 1) {
                name[nl++] = in[i++];
            }
            name[nl] = '\0';
            char val[256];
            if (env_get_(name, val, sizeof(val)) == 0) {
                size_t vl = strlen_(val);
                for (size_t k = 0; k < vl && o + 1 < outsz; k++) out[o++] = val[k];
            }
        } else {
            out[o++] = in[i++];
        }
    }
    out[o] = '\0';
}

/* Parse `line` into argv (NULL-terminated). Returns argc. Tokens are
 * whitespace-separated; supports double-quoted strings. Modifies `line`
 * in place. */
static int parse_args(char *line, char **argv, int max) {
    int argc = 0;
    char *p = line;
    while (*p && argc < max - 1) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        if (*p == '"') {
            p++;
            argv[argc++] = p;
            while (*p && *p != '"') p++;
            if (*p) { *p = '\0'; p++; }
        } else {
            argv[argc++] = p;
            while (*p && *p != ' ' && *p != '\t') p++;
            if (*p) { *p = '\0'; p++; }
        }
    }
    argv[argc] = NULL;
    return argc;
}

static long try_exec(const char *cmd, char **args, int nargs) {
    static char path[MAX_PATH];
    static const char *argv[MAX_ARGS + 2];

    int argc = 0;
    argv[argc++] = (char *)cmd;
    for (int i = 0; i < nargs && argc < MAX_ARGS + 1; i++) {
        argv[argc++] = args[i];
    }
    argv[argc] = NULL;

    /* If the command contains '/', it's a path — try it directly
     * (relative or absolute). The kernel resolves relative paths. */
    if (strchr_(cmd, '/')) {
        long ret = syscall2(SYS_EXEC, (long)cmd, (long)argv);
        if (ret >= 0) return ret;
        return -1;
    }

    /* Otherwise search PATH. First try the current directory (cwd),
     * then the standard tool directories. */
    static char cwd_prefix[MAX_PATH];
    long cwd_len = syscall2(SYS_GETCWD, (long)cwd_prefix, sizeof(cwd_prefix) - 1);
    if (cwd_len > 0) {
        size_t cl = (size_t)cwd_len;
        if (cl > 0 && cwd_prefix[cl - 1] != '/') {
            cwd_prefix[cl++] = '/';
            cwd_prefix[cl] = '\0';
        }
        size_t clen = strlen_(cmd);
        if (cl + clen < sizeof(cwd_prefix)) {
            memcpy_(cwd_prefix + cl, cmd, clen + 1);
            long ret = syscall2(SYS_EXEC, (long)cwd_prefix, (long)argv);
            if (ret >= 0) return ret;
        }
    }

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
        long ret = syscall2(SYS_EXEC, (long)path, (long)argv);
        if (ret >= 0) return ret;
    }
    return -1;
}

/* -------- Command history -------- */

#define HISTORY_MAX 256
#define HISTORY_LINE_MAX 256

static char history[HISTORY_MAX][HISTORY_LINE_MAX];
static int  history_count = 0;     /* total lines ever stored (monotonic) */
static int  history_pos = 0;       /* current navigation position */

static void history_push(const char *line) {
    if (!line[0]) return;  /* don't store empty lines */
    int idx = history_count % HISTORY_MAX;
    strcpy_(history[idx], line);
    history_count++;
}

/* -------- Line editor with cursor + history -------- */

/* Redraw the entire line: prompt + buffer content, positioning the
 * on-screen cursor at column (prompt_visible_width + pos).
 *
 * This re-prints the prompt every time because \r + \x1B[K (clear to
 * end of line) wipes everything from column 0 onward, including the
 * prompt. Without re-printing, the prompt would disappear on every
 * keystroke. */
static void redraw_line(const char *buf, int len, int pos) {
    /* \r = move to column 0, \x1B[K = clear to end of line */
    putc_('\r');
    puts_("\x1B[K");
    /* Re-print the prompt (updates prompt_visible_width). */
    print_prompt_internal();
    /* Print the buffer content. */
    for (int i = 0; i < len; i++) putc_(buf[i]);
    /* Move cursor back to the right position: prompt + pos columns. */
    putc_('\r');
    for (int i = 0; i < prompt_visible_width + pos; i++) puts_("\x1B[C");
    flush_();
}

/* -------- Tab completion -------- */

/* Try to complete the current word at the cursor position.
 * `buf` is the current line (NUL-terminated), `len` and `pos` are the
 * current length and cursor position. `max` is the buffer capacity.
 *
 * Completion logic:
 *   - Find the start of the current word (scan back from `pos` to the
 *     last space or start of line).
 *   - If the word is the first token (no space before it), search
 *     /System/Tool/ for matching command names.
 *   - If the word contains '/', split into directory + partial filename,
 *     and search that directory.
 *   - Otherwise (argument without '/'), search the current working
 *     directory.
 *   - If exactly one match: append the remaining characters.
 *   - If multiple matches: print them all on a new line, then redraw
 *     the prompt + line.
 */
static void tab_complete(char *buf, int *len, int *pos, int max) {
    /* Find the start of the current word. */
    int word_start = *pos;
    while (word_start > 0 && buf[word_start - 1] != ' ') word_start--;
    int word_len = *pos - word_start;
    if (word_len == 0) return;  /* nothing to complete */

    /* Extract the partial word. */
    char partial[256];
    if (word_len >= (int)sizeof(partial)) return;
    memcpy_(partial, buf + word_start, word_len);
    partial[word_len] = '\0';

    /* Determine the search directory and the partial filename. */
    char search_dir[MAX_PATH];
    char file_partial[256];
    int is_command = (word_start == 0);  /* first token = command */

    if (is_command) {
        /* Command completion: search /System/Tool/. */
        strcpy_(search_dir, "/System/Tool");
        strcpy_(file_partial, partial);
    } else {
        /* Path argument: find the last '/' in the partial. */
        char *slash = (char *)0;
        for (char *p = partial; *p; p++) if (*p == '/') slash = p;
        if (slash) {
            /* Split into dir + file. */
            size_t dlen = (size_t)(slash - partial);
            if (dlen == 0) {
                /* "/..." — root absolute path. */
                strcpy_(search_dir, "/");
            } else {
                if (dlen >= sizeof(search_dir)) return;
                memcpy_(search_dir, partial, dlen);
                search_dir[dlen] = '\0';
                /* If relative, prepend cwd. */
                if (search_dir[0] != '/') {
                    char tmp[MAX_PATH];
                    long cn = getcwd_(tmp, sizeof(tmp));
                    if (cn <= 0) { tmp[0] = '/'; tmp[1] = '\0'; }
                    size_t cl = strlen_(tmp);
                    if (cl > 0 && tmp[cl - 1] != '/' && cl < sizeof(tmp) - 1)
                        tmp[cl++] = '/';
                    size_t dl = strlen_(search_dir);
                    if (cl + dl >= sizeof(tmp)) return;
                    memcpy_(tmp + cl, search_dir, dl + 1);
                    memcpy_(search_dir, tmp, cl + dl + 1);
                }
            }
            strcpy_(file_partial, slash + 1);
        } else {
            /* No slash — search the current directory. */
            long cn = getcwd_(search_dir, sizeof(search_dir));
            if (cn <= 0) { search_dir[0] = '/'; search_dir[1] = '\0'; }
            strcpy_(file_partial, partial);
        }
    }

    /* Collect matching entries from the search directory. */
    char matches[32][64];
    int  match_types[32];
    int  n_matches = 0;
    int  partial_len = (int)strlen_(file_partial);

    for (unsigned long idx = 0; n_matches < 32; idx++) {
        char name[128];
        int t = readdir_(search_dir, idx, name, sizeof(name));
        if (t <= 0) break;
        /* Check if name starts with file_partial. */
        if (strncmp_(name, file_partial, partial_len) != 0) continue;
        /* Skip "." and ".." unless explicitly typed. */
        if (strcmp_(name, ".") == 0 || strcmp_(name, "..") == 0) {
            if (file_partial[0] != '.') continue;
        }
        strncpy_(matches[n_matches], name, sizeof(matches[0]) - 1);
        matches[n_matches][sizeof(matches[0]) - 1] = '\0';
        match_types[n_matches] = t;
        n_matches++;
    }

    if (n_matches == 0) {
        return;  /* no match, do nothing */
    }

    if (n_matches == 1) {
        /* Single match — complete it. Build the suffix to insert. */
        char suffix[128];
        int slen = 0;
        int comp_len = (int)strlen_(matches[0]);
        for (int i = partial_len; i < comp_len; i++)
            suffix[slen++] = matches[0][i];
        /* If it's a directory, append '/'. */
        bool is_dir = (match_types[0] == 2);
        if (is_dir) suffix[slen++] = '/';

        if (*len + slen >= max - 1) return;  /* would overflow */

        /* Shift the tail right to make room. */
        for (int i = *len; i > *pos; i--)
            buf[i + slen - 1] = buf[i - 1];
        /* Insert the suffix. */
        for (int i = 0; i < slen; i++)
            buf[*pos + i] = suffix[i];
        *len += slen;
        *pos += slen;
        buf[*len] = '\0';
        return;
    }

    /* Multiple matches — find the longest common prefix. */
    int common_len = (int)strlen_(matches[0]);
    for (int i = 1; i < n_matches; i++) {
        int j = 0;
        while (j < common_len && j < (int)strlen_(matches[i]) && matches[i][j] == matches[0][j])
            j++;
        common_len = j;
    }

    /* If the common prefix is longer than what's already typed,
     * complete up to the common prefix. */
    if (common_len > partial_len) {
        int to_insert = common_len - partial_len;
        if (*len + to_insert < max - 1) {
            for (int i = *len; i > *pos; i--)
                buf[i + to_insert - 1] = buf[i - 1];
            for (int i = 0; i < to_insert; i++)
                buf[*pos + i] = matches[0][partial_len + i];
            *len += to_insert;
            *pos += to_insert;
            buf[*len] = '\0';
            return;
        }
    }

    /* Otherwise, print all matches and redraw. */
    putc_('\n');
    for (int i = 0; i < n_matches; i++) {
        puts_(matches[i]);
        if (match_types[i] == 2) putc_('/');
        putc_(' ');
    }
    putc_('\n');
    flush_();
    /* redraw_line will be called by the caller. */
}

/* Read a line with full line-editing support.
 *
 * Returns the line length, or -1 if EOF (Ctrl+D on empty line).
 * After return, `buf` is NUL-terminated.
 *
 * Features:
 *   - Left/Right arrows: move cursor within the line
 *   - Up/Down arrows: navigate command history
 *   - Home/End: jump to start/end
 *   - Delete: remove char under cursor
 *   - Backspace: remove char before cursor
 *   - Ctrl+C: cancel current line, start fresh
 *   - Ctrl+D: on empty line = EOF; otherwise delete under cursor
 *   - Ctrl+L: clear screen, redraw prompt + line
 *   - Insert: typing inserts at cursor position, shifting rest right
 */
static int readline(char *buf, int max) {
    int len = 0;
    int pos = 0;    /* cursor position within buf (0..len) */
    int esc_state = 0;  /* 0=normal, 1=got ESC, 2=got ESC[, 3=got ESC[<digit> */
    int esc_param = 0;
    history_pos = history_count;  /* start "after" the last entry */

    for (;;) {
        char c;
        long n = syscall3(SYS_READ, 0, (long)&c, 1);
        if (n <= 0) { yield_(); continue; }

        /* -------- ANSI escape sequence parsing -------- */
        if (esc_state == 0 && c == 0x1B) {
            esc_state = 1;
            continue;
        }
        if (esc_state == 1) {
            if (c == '[') { esc_state = 2; esc_param = 0; continue; }
            if (c == 'O') { esc_state = 2; esc_param = 0; continue; } /* some terminals use ESC O */
            esc_state = 0;
            continue;
        }
        if (esc_state == 2) {
            if (c >= '0' && c <= '9') {
                esc_param = esc_param * 10 + (c - '0');
                continue;
            }
            /* Final byte. */
            esc_state = 0;
            switch (c) {
                case 'A':  /* Up arrow — recall previous history */
                    if (history_pos > 0 && history_count > 0) {
                        history_pos--;
                        int idx = history_pos % HISTORY_MAX;
                        len = 0;
                        for (int i = 0; history[idx][i] && len < max - 1; i++)
                            buf[len++] = history[idx][i];
                        buf[len] = '\0';
                        pos = len;
                        redraw_line(buf, len, pos);
                    }
                    continue;
                case 'B':  /* Down arrow — recall next history */
                    if (history_pos < history_count) {
                        history_pos++;
                        if (history_pos >= history_count) {
                            /* Past the end — clear to empty line. */
                            len = 0; pos = 0;
                        } else {
                            int idx = history_pos % HISTORY_MAX;
                            len = 0;
                            for (int i = 0; history[idx][i] && len < max - 1; i++)
                                buf[len++] = history[idx][i];
                            pos = len;
                        }
                        buf[len] = '\0';
                        redraw_line(buf, len, pos);
                    }
                    continue;
                case 'C':  /* Right arrow — move cursor right */
                    if (pos < len) {
                        pos++;
                        puts_("\x1B[C");
                        flush_();
                    }
                    continue;
                case 'D':  /* Left arrow — move cursor left */
                    if (pos > 0) {
                        pos--;
                        puts_("\x1B[D");
                        flush_();
                    }
                    continue;
                case 'H':  /* Home — jump to start */
                    while (pos > 0) { pos--; puts_("\x1B[D"); }
                    flush_();
                    continue;
                case 'F':  /* End — jump to end */
                    while (pos < len) { pos++; puts_("\x1B[C"); }
                    flush_();
                    continue;
                case '3':  /* Could be Delete (ESC[3~) — expect '~' next */
                    esc_state = 3;
                    continue;
                case '~':
                    /* Shouldn't reach here normally; handled in state 3. */
                    continue;
                default:
                    continue;
            }
        }
        if (esc_state == 3) {
            esc_state = 0;
            if (c == '~') {
                /* Delete key — remove char at cursor. */
                if (pos < len) {
                    for (int i = pos; i < len - 1; i++)
                        buf[i] = buf[i + 1];
                    len--;
                    buf[len] = '\0';
                    redraw_line(buf, len, pos);
                }
            }
            continue;
        }

        /* -------- Control characters -------- */
        if (c == 0x03) {
            /* Ctrl+C — cancel current line. */
            puts_("^C\n");
            flush_();
            buf[0] = '\0';
            return 0;
        }
        if (c == 0x04) {
            /* Ctrl+D — EOF on empty line, otherwise delete under cursor. */
            if (len == 0) {
                puts_("^D\n");
                flush_();
                return -1;  /* signal EOF */
            }
            if (pos < len) {
                for (int i = pos; i < len - 1; i++)
                    buf[i] = buf[i + 1];
                len--;
                buf[len] = '\0';
                redraw_line(buf, len, pos);
            }
            continue;
        }
        if (c == 0x0C) {
            /* Ctrl+L — clear screen, redraw prompt + line. */
            puts_("\x1B[2J\x1B[H");
            redraw_line(buf, len, pos);
            continue;
        }
        if (c == 0x15) {
            /* Ctrl+U — kill to beginning of line. */
            if (pos > 0) {
                for (int i = 0; i < len - pos; i++)
                    buf[i] = buf[i + pos];
                len -= pos;
                buf[len] = '\0';
                pos = 0;
                redraw_line(buf, len, pos);
            }
            continue;
        }
        if (c == 0x0B) {
            /* Ctrl+K — kill to end of line. */
            len = pos;
            buf[len] = '\0';
            redraw_line(buf, len, pos);
            continue;
        }

        if (c == '\r' || c == '\n') {
            putc_('\n');
            flush_();
            buf[len] = '\0';
            /* Save to history. */
            history_push(buf);
            return len;
        }
        if (c == 0x08 || c == 0x7F) {
            /* Backspace — remove char before cursor. */
            if (pos > 0) {
                for (int i = pos - 1; i < len - 1; i++)
                    buf[i] = buf[i + 1];
                len--;
                pos--;
                buf[len] = '\0';
                redraw_line(buf, len, pos);
            }
            continue;
        }
        if (c == '\t') {
            /* Tab — attempt completion of the current word. */
            tab_complete(buf, &len, &pos, max);
            redraw_line(buf, len, pos);
            continue;
        }
        if (c >= 0x20 && c < 0x7F) {
            /* Printable char — insert at cursor position. */
            if (len < max - 1) {
                for (int i = len; i > pos; i--)
                    buf[i] = buf[i - 1];
                buf[pos] = c;
                len++;
                pos++;
                buf[len] = '\0';
                redraw_line(buf, len, pos);
            }
            continue;
        }
    }
}

/* -------- Built-in commands -------- */

static int builtin_cd(char **args, int nargs) {
    if (nargs > 0) {
        if (chdir_(args[0]) < 0) {
            puts_("cd: cannot change to ");
            puts_(args[0]);
            putc_('\n');
            return 1;
        }
    } else {
        chdir_("/");
    }
    return 0;
}

static int builtin_export(char **args, int nargs) {
    if (nargs == 0) {
        /* Print all known env vars. */
        static const char *common[] = {
            "PATH", "HOME", "USER", "SHELL", "TERM", "HOSTNAME", "PS1", NULL
        };
        for (int i = 0; common[i]; i++) {
            char val[256];
            if (env_get_(common[i], val, sizeof(val)) == 0) {
                puts_("export ");
                puts_(common[i]);
                putc_('=');
                puts_(val);
                putc_('\n');
            }
        }
        return 0;
    }
    for (int i = 0; i < nargs; i++) {
        char *eq = strchr_mut_(args[i], '=');
        if (eq) {
            *eq = '\0';
            env_set_(args[i], eq + 1);
        } else {
            /* export NAME with no value -- no-op. */
        }
    }
    return 0;
}

static void show_help(void) {
    puts_("Solum OS Shell -- built-in commands:\n");
    puts_("  cd [path]       change directory\n");
    puts_("  pwd             print working directory\n");
    puts_("  export VAR=VAL  set environment variable\n");
    puts_("  help            show this help\n");
    puts_("  script FILE     run a SolumScript file\n");
    puts_("  exit [code]     quit shell\n");
    puts_("\nExternal programs (in /System/Tool/):\n");
    puts_("  ls cat echo touch clear pwd rm rmdir cp mv mkdir\n");
    puts_("  date uname ps kill sleep free env wc hostname whoami yes head\n");
    puts_("\nShell features:\n");
    puts_("  cmd1 | cmd2 | cmd3   pipeline\n");
    puts_("  cmd > file           redirect output\n");
    puts_("  cmd >> file          append output\n");
    puts_("  cmd < file           redirect input\n");
    puts_("  cmd1 ; cmd2          sequential\n");
    puts_("  $VAR                 env variable expansion\n");
    puts_("\nLine editing:\n");
    puts_("  Up/Down arrows       command history\n");
    puts_("  Left/Right arrows    move cursor\n");
    puts_("  Home/End             jump to start/end\n");
    puts_("  Delete               remove char at cursor\n");
    puts_("  Ctrl+C               cancel current line\n");
    puts_("  Ctrl+D               EOF (exit on empty line)\n");
    puts_("  Ctrl+L               clear screen\n");
    puts_("  Ctrl+U               kill to start of line\n");
    puts_("  Ctrl+K               kill to end of line\n");
    puts_("\nSolumScript:\n");
    puts_("  script FILE   run a .solum script\n");
    puts_("  (vars: let NAME=val; if/while/for; see `script --help`)\n");
}

/* -------- SolumScript (unique feature) -------- */

/* A minimal line-based scripting language. Syntax:
 *   # comment
 *   let NAME = VALUE
 *   echo TEXT
 *   if CMP left right    (op: eq ne lt gt le ge)
 *     ... block ...
 *   end
 *   while CMP left right
 *     ... block ...
 *   end
 *   for NAME in word1 word2 ...
 *     ... block ...
 *   end
 *   exec CMD ARGS...     (run external command)
 *   break / continue
 *
 * Variables use $NAME expansion. Nested blocks are supported up to 8 deep.
 */

struct script_ctx {
    char  vars_names[32][32];
    char  vars_values[32][128];
    int   vars_count;
    int   running;
};

static const char *script_lookup(struct script_ctx *c, const char *name) {
    for (int i = 0; i < c->vars_count; i++) {
        if (strcmp_(c->vars_names[i], name) == 0) return c->vars_values[i];
    }
    return "";
}

static void script_set(struct script_ctx *c, const char *name, const char *val) {
    for (int i = 0; i < c->vars_count; i++) {
        if (strcmp_(c->vars_names[i], name) == 0) {
            strcpy_(c->vars_values[i], val);
            return;
        }
    }
    if (c->vars_count < 32) {
        strcpy_(c->vars_names[c->vars_count], name);
        strcpy_(c->vars_values[c->vars_count], val);
        c->vars_count++;
    }
}

static void script_expand(struct script_ctx *c, const char *in, char *out, size_t outsz) {
    size_t o = 0;
    for (size_t i = 0; in[i] && o + 1 < outsz; ) {
        if (in[i] == '$' && in[i + 1]) {
            char name[64]; size_t nl = 0;
            i++;
            while (in[i] && (in[i] == '_' || (in[i] >= 'A' && in[i] <= 'Z') || (in[i] >= 'a' && in[i] <= 'z') || (in[i] >= '0' && in[i] <= '9')) && nl < sizeof(name) - 1) {
                name[nl++] = in[i++];
            }
            name[nl] = '\0';
            const char *v = script_lookup(c, name);
            size_t vl = strlen_(v);
            for (size_t k = 0; k < vl && o + 1 < outsz; k++) out[o++] = v[k];
        } else {
            out[o++] = in[i++];
        }
    }
    out[o] = '\0';
}

static int script_eval_cmp(const char *op, const char *a, const char *b) {
    /* Try numeric first. */
    long na = 0, nb = 0; int an = 1, bn = 1;
    for (const char *p = a; *p; p++) if (*p < '0' || *p > '9') an = 0;
    for (const char *p = b; *p; p++) if (*p < '0' || *p > '9') bn = 0;
    if (an && bn) { na = 0; for (const char *p = a; *p; p++) na = na * 10 + (*p - '0'); nb = 0; for (const char *p = b; *p; p++) nb = nb * 10 + (*p - '0'); }
    if (strcmp_(op, "eq") == 0) return an && bn ? na == nb : strcmp_(a, b) == 0;
    if (strcmp_(op, "ne") == 0) return an && bn ? na != nb : strcmp_(a, b) != 0;
    if (strcmp_(op, "lt") == 0) return an && bn ? na < nb : strcmp_(a, b) < 0;
    if (strcmp_(op, "gt") == 0) return an && bn ? na > nb : strcmp_(a, b) > 0;
    if (strcmp_(op, "le") == 0) return an && bn ? na <= nb : strcmp_(a, b) <= 0;
    if (strcmp_(op, "ge") == 0) return an && bn ? na >= nb : strcmp_(a, b) >= 0;
    return 0;
}

/* Read an entire file into a kmalloc-like static buffer. */
static long script_read_file(const char *path, char *buf, size_t bufsz) {
    int fd = open_(path, O_RDONLY, 0);
    if (fd < 0) return -1;
    long total = 0;
    long n;
    while (total < (long)bufsz - 1 && (n = read_(fd, buf + total, bufsz - 1 - total)) > 0) {
        total += n;
    }
    close_(fd);
    buf[total] = '\0';
    return total;
}

/* Find the matching 'end' line for the block starting at line `start`.
 * Returns the line index of the matching 'end', or -1 if not found.
 * `lines` is an array of char* (one per line); `count` is the total. */
static int script_find_end(char **lines, int count, int start, const char *open_kw) {
    int depth = 1;
    for (int i = start + 1; i < count; i++) {
        /* Skip leading whitespace. */
        char *p = lines[i];
        while (*p == ' ' || *p == '\t') p++;
        if (strncmp_(p, "if ", 3) == 0 || strncmp_(p, "if\t", 3) == 0 ||
            strncmp_(p, "while ", 6) == 0 || strncmp_(p, "while\t", 6) == 0 ||
            strncmp_(p, "for ", 4) == 0 || strncmp_(p, "for\t", 4) == 0) {
            depth++;
        } else if (strcmp_(p, "end") == 0) {
            depth--;
            if (depth == 0) return i;
        }
    }
    (void)open_kw;
    return -1;
}

static int script_run_lines(char **lines, int count, struct script_ctx *c);

static int script_run_block(char **lines, int count, int start, int end, struct script_ctx *c) {
    /* Run lines[start..end) (exclusive of the 'end'). Returns new line
     * index to continue from (i.e. `end`). */
    int i = start;
    while (i < end) {
        char *p = lines[i];
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#' || *p == '\0') { i++; continue; }

        if (strncmp_(p, "break", 5) == 0 && (p[5] == '\0' || p[5] == ' ')) {
            return -2;  /* signal break */
        }
        if (strncmp_(p, "continue", 8) == 0 && (p[8] == '\0' || p[8] == ' ')) {
            return -3;  /* signal continue */
        }
        if (strncmp_(p, "if ", 3) == 0 || strncmp_(p, "if\t", 3) == 0) {
            int end_line = script_find_end(lines, count, i, "if");
            if (end_line < 0) { puts_("script: unmatched if\n"); return -1; }
            /* Parse: if OP L R */
            char op[8], a[128], b[128];
            char expanded_a[256], expanded_b[256];
            /* Skip the "if " prefix. */
            char *args_p = p + 3;
            char *sp1 = strchr_mut_(args_p, ' ');
            if (!sp1) { puts_("script: bad if\n"); return -1; }
            *sp1 = '\0'; strcpy_(op, args_p);
            char *rest = sp1 + 1;
            char *sp2 = strchr_mut_(rest, ' ');
            if (!sp2) { puts_("script: bad if\n"); return -1; }
            *sp2 = '\0'; strcpy_(a, rest);
            strcpy_(b, sp2 + 1);
            script_expand(c, a, expanded_a, sizeof(expanded_a));
            script_expand(c, b, expanded_b, sizeof(expanded_b));
            if (script_eval_cmp(op, expanded_a, expanded_b)) {
                int r = script_run_block(lines, count, i + 1, end_line, c);
                if (r == -2 || r == -3) { i = end_line + 1; continue; }
                if (r < 0) return r;
            }
            i = end_line + 1;
            continue;
        }
        if (strncmp_(p, "while ", 6) == 0 || strncmp_(p, "while\t", 6) == 0) {
            int end_line = script_find_end(lines, count, i, "while");
            if (end_line < 0) { puts_("script: unmatched while\n"); return -1; }
            char op[8], a[128], b[128];
            char expanded_a[256], expanded_b[256];
            char *args_p = p + 6;
            char *sp1 = strchr_mut_(args_p, ' ');
            if (!sp1) { puts_("script: bad while\n"); return -1; }
            *sp1 = '\0'; strcpy_(op, args_p);
            char *rest = sp1 + 1;
            char *sp2 = strchr_mut_(rest, ' ');
            if (!sp2) { puts_("script: bad while\n"); return -1; }
            *sp2 = '\0'; strcpy_(a, rest);
            strcpy_(b, sp2 + 1);
            script_expand(c, a, expanded_a, sizeof(expanded_a));
            script_expand(c, b, expanded_b, sizeof(expanded_b));
            while (script_eval_cmp(op, expanded_a, expanded_b)) {
                int r = script_run_block(lines, count, i + 1, end_line, c);
                if (r == -2) break;     /* break */
                if (r == -3) continue;  /* continue */
                if (r < 0) return r;
                /* Re-evaluate condition with current var state. */
                script_expand(c, a, expanded_a, sizeof(expanded_a));
                script_expand(c, b, expanded_b, sizeof(expanded_b));
            }
            i = end_line + 1;
            continue;
        }
        if (strncmp_(p, "for ", 4) == 0 || strncmp_(p, "for\t", 4) == 0) {
            int end_line = script_find_end(lines, count, i, "for");
            if (end_line < 0) { puts_("script: unmatched for\n"); return -1; }
            /* Parse: for VAR in w1 w2 w3 */
            char varname[32];
            char *args_p = p + 4;
            char *sp = strchr_mut_(args_p, ' ');
            if (!sp) { puts_("script: bad for\n"); return -1; }
            *sp = '\0'; strcpy_(varname, args_p);
            char *rest = sp + 1;
            /* Expect "in ". */
            if (strncmp_(rest, "in ", 3) != 0 && strncmp_(rest, "in\t", 3) != 0) {
                puts_("script: for missing 'in'\n"); return -1;
            }
            rest += 3;
            /* Tokenize words. */
            static char words_buf[512];
            strcpy_(words_buf, rest);
            char *words[32]; int wc = 0;
            char *wp = words_buf;
            while (*wp && wc < 32) {
                while (*wp == ' ' || *wp == '\t') wp++;
                if (!*wp) break;
                words[wc++] = wp;
                while (*wp && *wp != ' ' && *wp != '\t') wp++;
                if (*wp) { *wp = '\0'; wp++; }
            }
            for (int w = 0; w < wc; w++) {
                char expanded[256];
                script_expand(c, words[w], expanded, sizeof(expanded));
                script_set(c, varname, expanded);
                int r = script_run_block(lines, count, i + 1, end_line, c);
                if (r == -2) break;
                if (r == -3) continue;
                if (r < 0) return r;
            }
            i = end_line + 1;
            continue;
        }
        /* Single-line statements. */
        int r = script_run_lines(&p, 1, c);
        if (r < 0 && r != -2 && r != -3) return r;
        i++;
    }
    return 0;
}

static int script_run_lines(char **lines, int count, struct script_ctx *c) {
    if (count == 1) {
        char *p = lines[0];
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#' || *p == '\0') return 0;
        if (strncmp_(p, "let ", 4) == 0) {
            char *rest = p + 4;
            char *eq = strchr_mut_(rest, '=');
            if (!eq) { puts_("script: bad let (need NAME = VALUE)\n"); return -1; }
            *eq = '\0';
            char *name = rest;
            while (*name == ' ') name++;
            char *nend = name + strlen_(name);
            while (nend > name && (nend[-1] == ' ')) *--nend = '\0';
            char value[256];
            char expanded[256];
            /* Skip leading spaces in value. */
            char *vp = eq + 1;
            while (*vp == ' ') vp++;
            strcpy_(value, vp);
            script_expand(c, value, expanded, sizeof(expanded));
            script_set(c, name, expanded);
            return 0;
        }
        if (strncmp_(p, "echo ", 5) == 0 || strncmp_(p, "echo\t", 5) == 0) {
            char expanded[512];
            script_expand(c, p + 5, expanded, sizeof(expanded));
            puts_(expanded);
            putc_('\n');
            flush_();
            return 0;
        }
        if (strncmp_(p, "exec ", 5) == 0 || strncmp_(p, "exec\t", 5) == 0) {
            char expanded[512];
            script_expand(c, p + 5, expanded, sizeof(expanded));
            static char *argv[16];
            int argc = parse_args(expanded, argv, 16);
            if (argc > 0) {
                try_exec(argv[0], argv + 1, argc - 1);
            }
            return 0;
        }
        if (strcmp_(p, "break") == 0) return -2;
        if (strcmp_(p, "continue") == 0) return -3;
        /* Unknown line: treat as exec shorthand. */
        char expanded[512];
        script_expand(c, p, expanded, sizeof(expanded));
        static char *argv[16];
        int argc = parse_args(expanded, argv, 16);
        if (argc > 0) {
            try_exec(argv[0], argv + 1, argc - 1);
        }
        return 0;
    }
    return script_run_block(lines, count, 0, count, c);
}

static int run_script(const char *path) {
    if (strcmp_(path, "--help") == 0) {
        puts_("SolumScript -- a tiny line-based scripting language.\n\n");
        puts_("Syntax:\n");
        puts_("  # comment\n");
        puts_("  let NAME = VALUE      assign variable\n");
        puts_("  echo TEXT             print text ($VAR expanded)\n");
        puts_("  exec CMD ARGS...      run external command\n");
        puts_("  if OP L R             conditional (OP: eq ne lt gt le ge)\n");
        puts_("    ...block...\n");
        puts_("  end\n");
        puts_("  while OP L R          loop\n");
        puts_("    ...block...\n");
        puts_("  end\n");
        puts_("  for VAR in w1 w2 ...  iterate over words\n");
        puts_("    ...block...\n");
        puts_("  end\n");
        puts_("  break / continue      loop control\n");
        puts_("\nVariables are expanded via $NAME everywhere.\n");
        puts_("Files run with: script FILE.solum\n");
        flush_();
        return 0;
    }
    static char buf[8192];
    long n = script_read_file(path, buf, sizeof(buf));
    if (n < 0) {
        puts_("script: cannot read ");
        puts_(path);
        putc_('\n');
        flush_();
        return 1;
    }
    /* Split into lines. */
    static char *lines[512];
    int count = 0;
    char *p = buf;
    while (*p && count < 512) {
        lines[count++] = p;
        while (*p && *p != '\n') p++;
        if (*p) { *p = '\0'; p++; }
    }
    struct script_ctx c;
    memset_(&c, 0, sizeof(c));
    c.running = 1;
    int r = script_run_block(lines, count, 0, count, &c);
    if (r < 0 && r != -2 && r != -3) {
        puts_("script: error\n");
        flush_();
        return 1;
    }
    return 0;
}

/* -------- Pipeline / redirect execution -------- */

/* A single stage in a parsed pipeline. */
struct stage {
    char *argv[MAX_ARGS + 1];
    int   argc;
    char *redir_out;    /* NULL or path; if non-NULL, write stdout here */
    char *redir_in;     /* NULL or path; if non-NULL, read stdin here  */
    int   append;       /* 1 = append (>>), 0 = truncate (>) */
};

/* Execute a parsed pipeline. */
static int exec_pipeline(struct stage *stages, int n) {
    if (n == 0) return 0;

    /* Single-stage fast path (no pipes needed). */
    if (n == 1) {
        struct stage *s = &stages[0];
        int saved_stdout = -1, saved_stdin = -1;
        if (s->redir_out) {
            static char rpath[256];
            build_path(s->redir_out, rpath, sizeof(rpath));
            int flags = O_WRONLY | O_CREAT;
            if (s->append) flags |= O_APPEND; else flags |= O_TRUNC;
            long fd = syscall3(SYS_OPEN, (long)rpath, flags, 0644);
            if (fd < 0) { puts_("sh: cannot create "); puts_(s->redir_out); putc_('\n'); return 1; }
            saved_stdout = 4;
            syscall2(SYS_DUP2, 1, saved_stdout);
            syscall2(SYS_DUP2, fd, 1);
            syscall1(SYS_CLOSE, fd);
        }
        if (s->redir_in) {
            static char rpath[256];
            build_path(s->redir_in, rpath, sizeof(rpath));
            long fd = syscall3(SYS_OPEN, (long)rpath, O_RDONLY, 0);
            if (fd < 0) { puts_("sh: cannot open "); puts_(s->redir_in); putc_('\n'); return 1; }
            saved_stdin = 5;
            syscall2(SYS_DUP2, 0, saved_stdin);
            syscall2(SYS_DUP2, fd, 0);
            syscall1(SYS_CLOSE, fd);
        }
        long ret = try_exec(s->argv[0], s->argv + 1, s->argc - 1);
        if (ret < 0) {
            puts_(s->argv[0]);
            puts_(": command not found\n");
        }
        if (saved_stdout >= 0) {
            syscall2(SYS_DUP2, saved_stdout, 1);
            syscall1(SYS_CLOSE, saved_stdout);
        }
        if (saved_stdin >= 0) {
            syscall2(SYS_DUP2, saved_stdin, 0);
            syscall1(SYS_CLOSE, saved_stdin);
        }
        return (int)ret;
    }

    /* Multi-stage pipeline. We need fork(), but our fork requires
     * the child to continue executing the same binary. Since the
     * shell is the only binary, the child must inherit the pipeline
     * state and run the right stage. This is complex without a
     * proper fork+exec; for now, we approximate by running each
     * stage to completion in sequence, piping through a temp file.
     *
     * This is a simplification -- real concurrent pipes need fork.
     */
    static char tmp[2][256];
    int cur = 0;
    tmp[0][0] = '\0'; tmp[1][0] = '\0';
    for (int i = 0; i < n; i++) {
        struct stage *s = &stages[i];
        /* Set up stdin: from previous stage's temp file if i > 0. */
        int saved_stdin = -1, saved_stdout = -1;
        if (i > 0) {
            /* Open temp file for reading. */
            int fd = open_(tmp[cur], O_RDONLY, 0);
            if (fd >= 0) {
                saved_stdin = 5;
                syscall2(SYS_DUP2, 0, saved_stdin);
                syscall2(SYS_DUP2, fd, 0);
                syscall1(SYS_CLOSE, fd);
            }
        }
        /* Set up stdout: to next temp file if i < n-1, else to real stdout. */
        if (i < n - 1) {
            int next = cur ^ 1;
            /* Build temp path in /Temp. */
            static char tname[32];
            /* Use PID to namespace. */
            long pid = getpid_();
            /* Build "/Temp/.pipe.PID.STAGE". */
            char *p = tname;
            strcpy_(p, "/Temp/.pipe."); p += strlen_("/Temp/.pipe.");
            /* write pid */
            char num[16]; int nl = 0;
            long pp = pid; if (pp == 0) pp = 1;
            while (pp > 0) { num[nl++] = '0' + (pp % 10); pp /= 10; }
            while (nl > 0) *p++ = num[--nl];
            *p++ = '.';
            /* stage number */
            int si = i; char sn[8]; int sl = 0;
            if (si == 0) sn[sl++] = '0';
            while (si > 0) { sn[sl++] = '0' + (si % 10); si /= 10; }
            while (sl > 0) *p++ = sn[--sl];
            *p = '\0';
            strcpy_(tmp[next], tname);
            int fd = open_(tmp[next], O_WRONLY | O_CREAT | O_TRUNC, 0644);
            if (fd >= 0) {
                saved_stdout = 4;
                syscall2(SYS_DUP2, 1, saved_stdout);
                syscall2(SYS_DUP2, fd, 1);
                syscall1(SYS_CLOSE, fd);
            }
        }
        /* Run this stage. */
        long ret = try_exec(s->argv[0], s->argv + 1, s->argc - 1);
        if (ret < 0) {
            puts_(s->argv[0]);
            puts_(": command not found\n");
        }
        /* Restore stdin/stdout. */
        if (saved_stdout >= 0) {
            syscall2(SYS_DUP2, saved_stdout, 1);
            syscall1(SYS_CLOSE, saved_stdout);
        }
        if (saved_stdin >= 0) {
            syscall2(SYS_DUP2, saved_stdin, 0);
            syscall1(SYS_CLOSE, saved_stdin);
        }
        cur ^= 1;
    }
    /* Clean up temp files. */
    for (int i = 0; i < 2; i++) {
        if (tmp[i][0]) unlink_(tmp[i]);
    }
    return 0;
}

/* Parse a single command segment (one stage of a pipeline) into a
 * stage struct. Handles > >> < redirections. */
static void parse_stage(char *seg, struct stage *s) {
    s->argc = 0;
    s->redir_out = NULL;
    s->redir_in = NULL;
    s->append = 0;

    char *p = seg;
    char *tok_start = NULL;
    while (*p) {
        if (*p == ' ' || *p == '\t') {
            if (tok_start) {
                *p = '\0';
                if (s->argc < MAX_ARGS) s->argv[s->argc++] = tok_start;
                tok_start = NULL;
            }
            p++;
        } else if (*p == '>') {
            if (tok_start) {
                *p = '\0';
                if (s->argc < MAX_ARGS) s->argv[s->argc++] = tok_start;
                tok_start = NULL;
            }
            p++;
            if (*p == '>') { s->append = 1; p++; }
            while (*p == ' ') p++;
            s->redir_out = p;
            while (*p && *p != ' ' && *p != '>' && *p != '<') p++;
            if (*p) { *p = '\0'; p++; }
        } else if (*p == '<') {
            if (tok_start) {
                *p = '\0';
                if (s->argc < MAX_ARGS) s->argv[s->argc++] = tok_start;
                tok_start = NULL;
            }
            p++;
            while (*p == ' ') p++;
            s->redir_in = p;
            while (*p && *p != ' ' && *p != '>' && *p != '<') p++;
            if (*p) { *p = '\0'; p++; }
        } else {
            if (!tok_start) tok_start = p;
            p++;
        }
    }
    if (tok_start) {
        if (s->argc < MAX_ARGS) s->argv[s->argc++] = tok_start;
    }
    s->argv[s->argc] = NULL;
}

/* Split a line on unquoted '|' into stages. Returns stage count. */
static int split_pipes(char *line, char **stages, int max) {
    int n = 0;
    char *start = line;
    char *p = line;
    int in_quote = 0;
    while (*p) {
        if (*p == '"') in_quote = !in_quote;
        if (*p == '|' && !in_quote) {
            *p = '\0';
            if (n < max) stages[n++] = start;
            start = p + 1;
        }
        p++;
    }
    if (n < max) stages[n++] = start;
    return n;
}

/* Split a line on unquoted ';' into commands. Returns command count. */
static int split_semicolons(char *line, char **cmds, int max) {
    int n = 0;
    char *start = line;
    char *p = line;
    int in_quote = 0;
    while (*p) {
        if (*p == '"') in_quote = !in_quote;
        if (*p == ';' && !in_quote) {
            *p = '\0';
            if (n < max) cmds[n++] = start;
            start = p + 1;
        }
        p++;
    }
    if (n < max) cmds[n++] = start;
    return n;
}

static void run_command(char *cmd_line) {
    /* Expand env vars. */
    static char expanded[MAX_LINE * 2];
    expand_vars(cmd_line, expanded, sizeof(expanded));

    /* Split into pipeline stages. */
    char *stage_strs[MAX_STAGES];
    int nstages = split_pipes(expanded, stage_strs, MAX_STAGES);
    struct stage stages[MAX_STAGES];
    for (int i = 0; i < nstages; i++) {
        parse_stage(stage_strs[i], &stages[i]);
        if (stages[i].argc == 0) return;  /* empty stage */
    }

    /* Check for built-in (only if single-stage). */
    if (nstages == 1 && stages[0].argc > 0) {
        char *cmd = stages[0].argv[0];
        char **args = stages[0].argv + 1;
        int nargs = stages[0].argc - 1;

        if (strcmp_(cmd, "cd") == 0) { builtin_cd(args, nargs); return; }
        if (strcmp_(cmd, "pwd") == 0) {
            update_cwd();
            puts_(cwd); putc_('\n'); flush_();
            return;
        }
        if (strcmp_(cmd, "export") == 0) { builtin_export(args, nargs); return; }
        if (strcmp_(cmd, "exit") == 0 || strcmp_(cmd, "quit") == 0) {
            int code = 0;
            if (nargs > 0) { code = 0; for (const char *q = args[0]; *q >= '0' && *q <= '9'; q++) code = code * 10 + (*q - '0'); }
            puts_("Goodbye!\n"); flush_();
            exit_(code);
        }
        if (strcmp_(cmd, "help") == 0) { show_help(); flush_(); return; }
        if (strcmp_(cmd, "script") == 0) {
            if (nargs == 0) { puts_("usage: script FILE\n"); return; }
            run_script(args[0]);
            return;
        }
    }

    exec_pipeline(stages, nstages);
    flush_();
}

int main(int argc, char **argv) {
    (void)argc; (void)argv;

    puts_("\n========================================\n");
    puts_("  Solum OS Shell\n");
    puts_("  Type 'help' for commands.\n");
    puts_("========================================\n\n");
    flush_();

    /* Initialise default env. HOSTNAME is read dynamically from the
     * kernel (which reads /System/Config/HostName), never hardcoded. */
    env_set_("PATH", "/System/Tool:/Application");
    env_set_("HOME", "/User/root");
    env_set_("USER", "root");
    env_set_("SHELL", "/System/Tool/sh");
    env_set_("TERM", "solum-tty");
    char host[64];
    if (hostname_(host, sizeof(host)) >= 0 && host[0]) {
        env_set_("HOSTNAME", host);
    } else {
        /* Fallback: get nodename from uname. */
        struct solum_utsname uts;
        if (uname_(&uts) == 0) env_set_("HOSTNAME", uts.nodename);
    }

    chdir_("/");

    char line[MAX_LINE];
    for (;;) {
        show_prompt();

        int len = readline(line, sizeof(line));
        if (len < 0) {
            /* EOF (Ctrl+D on empty line) — exit shell. */
            puts_("Goodbye!\n");
            flush_();
            exit_(0);
        }
        if (len == 0) continue;

        /* Split on ';' into multiple commands. */
        char *cmds[16];
        int ncmds = split_semicolons(line, cmds, 16);
        for (int i = 0; i < ncmds; i++) {
            /* Trim leading spaces. */
            char *p = cmds[i];
            while (*p == ' ' || *p == '\t') p++;
            if (*p == '\0') continue;
            run_command(p);
        }
        flush_();
    }
    return 0;
}
