#include "desktop.h"
#include "gfx.h"
#include "font8x16.h"
#include "heap.h"
#include "pmm.h"
#include "pit.h"
#include "rtc.h"
#include "pci.h"
#include "cpuid.h"
#include "vfs.h"
#include "unix.h"
#include "elf.h"
#include "net.h"
#include "http.h"
#include "task.h"
#include "power.h"
#include "fb.h"
#include "string.h"
#include "serial.h"

#define TERM_LINES   140
#define TERM_COLS    80
#define TERM_HIST    16
#define TERM_INPUT   160
#define SHELL_OUT_SZ 16384

typedef struct {
    char     lines[TERM_LINES][TERM_COLS];
    uint32_t colors[TERM_LINES];
    int      line_count;
    int      head;
    char     input[TERM_INPUT];
    int      input_len;
    char     history[TERM_HIST][TERM_INPUT];
    int      hist_count;
    int      hist_pos;
    char     cwd[VFS_PATH_MAX];
    int      last_rc;
} term_state_t;

typedef struct {
    char  *buf;
    size_t len;
    size_t cap;
} sbuf_t;

static void sb_append(sbuf_t *sb, const char *s, size_t n) {
    if (!sb || !sb->buf || !s) return;
    if (sb->len + n + 1 >= sb->cap) {
        if (sb->len + 1 >= sb->cap) return;
        n = sb->cap - 1 - sb->len;
    }
    memcpy(sb->buf + sb->len, s, n);
    sb->len += n;
    sb->buf[sb->len] = '\0';
}

static void sb_puts(sbuf_t *sb, const char *s) {
    if (s) sb_append(sb, s, strlen(s));
}

static void sb_line(sbuf_t *sb, const char *s) {
    sb_puts(sb, s);
    sb_append(sb, "\n", 1);
}

static void term_push_line(term_state_t *st, const char *text, uint32_t color) {
    if (st->line_count < TERM_LINES) {
        int idx = (st->head + st->line_count) % TERM_LINES;
        strncpy(st->lines[idx], text, TERM_COLS - 1);
        st->lines[idx][TERM_COLS - 1] = '\0';
        st->colors[idx] = color;
        st->line_count++;
    } else {
        strncpy(st->lines[st->head], text, TERM_COLS - 1);
        st->lines[st->head][TERM_COLS - 1] = '\0';
        st->colors[st->head] = color;
        st->head = (st->head + 1) % TERM_LINES;
    }
}

static void term_print(term_state_t *st, const char *text, uint32_t color) {
    if (!text) return;
    char buf[TERM_COLS];
    int bi = 0;
    for (const char *p = text; *p; p++) {
        if (*p == '\r') continue;
        if (*p == '\n') {
            buf[bi] = '\0';
            term_push_line(st, buf, color);
            bi = 0;
        } else if (*p >= 0x20 && *p <= 0x7E) {
            if (bi >= TERM_COLS - 1) {
                buf[bi] = '\0';
                term_push_line(st, buf, color);
                bi = 0;
            }
            buf[bi++] = *p;
        }
    }
    if (bi > 0) {
        buf[bi] = '\0';
        term_push_line(st, buf, color);
    }
}

static void term_cmd_sysinfo(term_state_t *st) {
    const cpu_info_t *cpu = cpuid_get_info();
    pmm_stats_t pm;
    pmm_get_stats(&pm);
    const net_state_t *ns = net_get_state();
    uint64_t up_s = pit_get_uptime_ms() / 1000ULL;
    char line[TERM_COLS], sip[20];
    net_ip_to_str(ns->ip, sip, sizeof(sip));

    term_push_line(st, "   __  __ _                  _    ___  ____  ", 0xFF38BDF8);
    term_push_line(st, "  |  \\/  (_) __ _ _   _  ___| |  / _ \\/ ___| ", 0xFF38BDF8);
    term_push_line(st, "  | |\\/| | |/ _` | | | |/ _ \\ | | | | \\___ \\ ", 0xFF7DD3FC);
    term_push_line(st, "  | |  | | | (_| | |_| |  __/ | | |_| |___) |", 0xFF0EA5E9);
    term_push_line(st, "  |_|  |_|_|\\__, |\\__,_|\\___|_|  \\___/|____/ ", 0xFF0284C7);
    term_push_line(st, "            |___/     v1.0.0 (x86_64 POSIX)  ", 0xFF64748B);
    term_push_line(st, "", 0xFFFFFFFF);
    term_push_line(st, "  OS      : Miguel OS 1.0.0 (Apache-2.0)", 0xFFE2E8F0);
    snprintf(line, sizeof(line), "  CPU     : %s", cpu->brand);
    term_push_line(st, line, 0xFFE2E8F0);
    snprintf(line, sizeof(line), "  Memory  : %llu MiB / %llu MiB usable",
             (unsigned long long)(pm.used_bytes / (1024ULL * 1024ULL)),
             (unsigned long long)(pm.total_bytes / (1024ULL * 1024ULL)));
    term_push_line(st, line, 0xFFE2E8F0);
    snprintf(line, sizeof(line), "  Network : %s (%s)",
             ns->dhcp_ok ? sip : "offline", ns->ready ? ns->nic_name : "no NIC");
    term_push_line(st, line, ns->dhcp_ok ? 0xFF34D399 : 0xFFFBBF24);
    snprintf(line, sizeof(line), "  Uptime  : %llus   Shell: msh (Unix-compat)", (unsigned long long)up_s);
    term_push_line(st, line, 0xFF94A3B8);
    term_push_line(st, "  Try: 'curl http://example.com' | 'posix-test' | 'help'", 0xFF34D399);
}

static bool eval_calc_expr(const char *expr, char *out, size_t out_sz) {
    while (*expr == ' ') expr++;
    bool neg1 = false;
    if (*expr == '-') { neg1 = true; expr++; }
    int64_t a = 0; bool got_a = false;
    while (*expr >= '0' && *expr <= '9') { a = a * 10 + (*expr++ - '0'); got_a = true; }
    if (neg1) a = -a;
    while (*expr == ' ') expr++;
    char op = *expr++;
    while (*expr == ' ') expr++;
    bool neg2 = false;
    if (*expr == '-') { neg2 = true; expr++; }
    int64_t b = 0; bool got_b = false;
    while (*expr >= '0' && *expr <= '9') { b = b * 10 + (*expr++ - '0'); got_b = true; }
    if (neg2) b = -b;
    if (!got_a || !got_b) return false;
    int64_t res = 0;
    switch (op) {
        case '+': res = a + b; break;
        case '-': res = a - b; break;
        case '*': res = a * b; break;
        case '/': if (!b) { snprintf(out, out_sz, "Error: divide by zero"); return true; } res = a / b; break;
        case '%': if (!b) { snprintf(out, out_sz, "Error: modulo by zero"); return true; } res = a % b; break;
        default: return false;
    }
    snprintf(out, out_sz, "%lld", (long long)res);
    return true;
}

static void expand_vars(const char *in, char *out, size_t osz) {
    size_t oi = 0;
    const char *p = in;
    bool in_sq = false;
    while (*p && oi + 1 < osz) {
        if (*p == '\'') { in_sq = !in_sq; out[oi++] = *p++; continue; }
        if (!in_sq && *p == '$') {
            p++;
            char name[32];
            size_t ni = 0;
            if (*p == '?') { name[ni++] = *p++; }
            else {
                while (((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') ||
                        (*p >= '0' && *p <= '9') || *p == '_') && ni + 1 < sizeof(name)) {
                    name[ni++] = *p++;
                }
            }
            name[ni] = '\0';
            if (ni > 0) {
                const char *val = unix_getenv(name);
                if (val) {
                    while (*val && oi + 1 < osz) out[oi++] = *val++;
                }
            } else if (oi + 1 < osz) {
                out[oi++] = '$';
            }
            continue;
        }
        if (!in_sq && *p == '~' && (p == in || *(p - 1) == ' ') &&
            (*(p + 1) == '/' || *(p + 1) == '\0' || *(p + 1) == ' ')) {
            const char *home = unix_getenv("HOME");
            if (!home) home = "/home/miguel";
            while (*home && oi + 1 < osz) out[oi++] = *home++;
            p++;
            continue;
        }
        out[oi++] = *p++;
    }
    out[oi] = '\0';
}

static int tokenize(char *line, char *argv[], int max_args) {
    int argc = 0;
    char *p = line;
    while (*p && argc < max_args) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        char quote = 0;
        if (*p == '"' || *p == '\'') quote = *p++;
        argv[argc++] = p;
        char *dst = p;
        while (*p) {
            if (quote) {
                if (*p == quote) { p++; break; }
            } else if (*p == ' ' || *p == '\t') {
                p++;
                break;
            }
            *dst++ = *p++;
        }
        *dst = '\0';
    }
    return argc;
}

static void fmt_mode(uint32_t m, char out[11]) {
    out[0] = S_ISDIR(m) ? 'd' : (S_ISCHR(m) ? 'c' : '-');
    out[1] = (m & 0400U) ? 'r' : '-';
    out[2] = (m & 0200U) ? 'w' : '-';
    out[3] = (m & 0100U) ? 'x' : '-';
    out[4] = (m & 0040U) ? 'r' : '-';
    out[5] = (m & 0020U) ? 'w' : '-';
    out[6] = (m & 0010U) ? 'x' : '-';
    out[7] = (m & 0004U) ? 'r' : '-';
    out[8] = (m & 0002U) ? 'w' : '-';
    out[9] = (m & 0001U) ? 'x' : '-';
    out[10] = '\0';
}

static void find_recursive(const char *path, sbuf_t *out, int depth) {
    if (depth > 6) return;
    sb_line(out, path);
    vfs_dirent_t ents[32];
    int n = vfs_list_dir(path, ents, 32);
    for (int i = 0; i < n; i++) {
        char child[VFS_PATH_MAX];
        if (strcmp(path, "/") == 0) snprintf(child, sizeof(child), "/%s", ents[i].name);
        else snprintf(child, sizeof(child), "%s/%s", path, ents[i].name);
        if (ents[i].is_dir) find_recursive(child, out, depth + 1);
        else sb_line(out, child);
    }
}

static uint32_t parse_octal(const char *s) {
    uint32_t v = 0;
    while (*s >= '0' && *s <= '7') v = v * 8U + (uint32_t)(*s++ - '0');
    return v;
}

static void exec_line(term_state_t *st, const char *raw);

static int exec_stage(term_state_t *st, char *cmd_str, const char *stdin_data,
                      sbuf_t *out, bool *want_clear) {
    char *argv[24];
    char *in_file = NULL;
    char *out_file = NULL;
    bool append = false;

    int raw_argc = tokenize(cmd_str, argv, 24);
    char *cargv[24];
    int argc = 0;
    for (int i = 0; i < raw_argc; i++) {
        if (strcmp(argv[i], ">") == 0 && i + 1 < raw_argc) {
            out_file = argv[++i]; append = false;
        } else if (strcmp(argv[i], ">>") == 0 && i + 1 < raw_argc) {
            out_file = argv[++i]; append = true;
        } else if (strcmp(argv[i], "<") == 0 && i + 1 < raw_argc) {
            in_file = argv[++i];
        } else {
            cargv[argc++] = argv[i];
        }
    }
    if (argc == 0) return 0;

    char *in_alloc = NULL;
    const char *in = stdin_data ? stdin_data : "";
    if (in_file) {
        char path[VFS_PATH_MAX];
        vfs_normalize_path(st->cwd, in_file, path, sizeof(path));
        in_alloc = (char *)kmalloc(SHELL_OUT_SZ);
        if (in_alloc && vfs_read_file(path, in_alloc, SHELL_OUT_SZ, NULL)) {
            in = in_alloc;
        } else {
            sb_line(out, "msh: cannot open input file");
            if (in_alloc) kfree(in_alloc);
            return 1;
        }
    }

    sbuf_t local_out = *out;
    char *redir_buf = NULL;
    if (out_file) {
        redir_buf = (char *)kmalloc(SHELL_OUT_SZ);
        if (redir_buf) {
            redir_buf[0] = '\0';
            local_out.buf = redir_buf;
            local_out.len = 0;
            local_out.cap = SHELL_OUT_SZ;
        }
    }

    const char *cmd = cargv[0];
    int rc = 0;
    char line[TERM_COLS * 2];

    if (strcmp(cmd, "help") == 0) {
        sb_line(&local_out, "Unix: ls[-la] cd pwd cat head tail grep wc cp mv rm mkdir chmod stat");
        sb_line(&local_out, "      find echo env export unset id whoami hostname which file df");
        sb_line(&local_out, "      uname date uptime free ps lspci sh posix-test (pipes | > >> < && ;)");
        sb_line(&local_out, "Net : ifconfig/ip dhcp arp ping nslookup curl[-I -o f] wget netstat");
        sb_line(&local_out, "Sys : sysinfo/neofetch calc open <app|browser> clear reboot shutdown");
    } else if (strcmp(cmd, "clear") == 0) {
        if (want_clear) *want_clear = true;
    } else if (strcmp(cmd, "sysinfo") == 0 || strcmp(cmd, "neofetch") == 0) {
        term_cmd_sysinfo(st);
    } else if (strcmp(cmd, "uname") == 0) {
        struct unix_utsname un;
        unix_uname(&un);
        if (argc > 1 && strcmp(cargv[1], "-a") == 0) {
            snprintf(line, sizeof(line), "%s %s %s %s %s", un.sysname, un.nodename, un.release, un.version, un.machine);
        } else if (argc > 1 && strcmp(cargv[1], "-r") == 0) strcpy(line, un.release);
        else if (argc > 1 && strcmp(cargv[1], "-m") == 0) strcpy(line, un.machine);
        else if (argc > 1 && strcmp(cargv[1], "-n") == 0) strcpy(line, un.nodename);
        else strcpy(line, un.sysname);
        sb_line(&local_out, line);
    } else if (strcmp(cmd, "pwd") == 0) {
        sb_line(&local_out, st->cwd);
    } else if (strcmp(cmd, "whoami") == 0) {
        sb_line(&local_out, unix_getenv("USER") ? unix_getenv("USER") : "miguel");
    } else if (strcmp(cmd, "id") == 0) {
        sb_line(&local_out, "uid=1000(miguel) gid=1000(miguel) groups=1000(miguel)");
    } else if (strcmp(cmd, "hostname") == 0) {
        sb_line(&local_out, "miguel-os");
    } else if (strcmp(cmd, "echo") == 0) {
        for (int i = 1; i < argc; i++) {
            if (i > 1) sb_append(&local_out, " ", 1);
            sb_puts(&local_out, cargv[i]);
        }
        sb_append(&local_out, "\n", 1);
    } else if (strcmp(cmd, "env") == 0) {
        int n = unix_env_count();
        for (int i = 0; i < n; i++) {
            const char *k = NULL, *v = NULL;
            if (unix_env_entry(i, &k, &v)) {
                snprintf(line, sizeof(line), "%s=%s", k, v);
                sb_line(&local_out, line);
            }
        }
    } else if (strcmp(cmd, "export") == 0 && argc > 1) {
        char *eq = strchr(cargv[1], '=');
        if (eq) { *eq = '\0'; unix_setenv(cargv[1], eq + 1); }
        else { rc = 1; sb_line(&local_out, "usage: export KEY=VALUE"); }
    } else if (strcmp(cmd, "unset") == 0 && argc > 1) {
        unix_unsetenv(cargv[1]);
    } else if (strcmp(cmd, "which") == 0 && argc > 1) {
        char p1[VFS_PATH_MAX];
        snprintf(p1, sizeof(p1), "/usr/bin/%s", cargv[1]);
        if (vfs_resolve(p1)) sb_line(&local_out, p1);
        else { snprintf(line, sizeof(line), "%s: msh built-in", cargv[1]); sb_line(&local_out, line); }
    } else if (strcmp(cmd, "cd") == 0) {
        const char *dest = (argc > 1) ? cargv[1] : "/home/miguel";
        char target[VFS_PATH_MAX];
        vfs_normalize_path(st->cwd, dest, target, sizeof(target));
        vfs_node_t *n = vfs_resolve(target);
        if (n && n->is_dir) {
            strncpy(st->cwd, target, sizeof(st->cwd) - 1);
            unix_setenv("PWD", st->cwd);
        } else {
            sb_line(&local_out, "cd: directory not found"); rc = 1;
        }
    } else if (strcmp(cmd, "ls") == 0) {
        bool long_fmt = false, show_all = false;
        const char *arg_path = NULL;
        for (int i = 1; i < argc; i++) {
            if (cargv[i][0] == '-') {
                if (strchr(cargv[i], 'l')) long_fmt = true;
                if (strchr(cargv[i], 'a')) show_all = true;
            } else arg_path = cargv[i];
        }
        char target[VFS_PATH_MAX];
        vfs_normalize_path(st->cwd, arg_path ? arg_path : st->cwd, target, sizeof(target));
        vfs_dirent_t ents[48];
        int cnt = vfs_list_dir(target, ents, 48);
        if (cnt < 0) { sb_line(&local_out, "ls: not a directory"); rc = 1; }
        else {
            for (int i = 0; i < cnt; i++) {
                if (!show_all && ents[i].name[0] == '.') continue;
                if (long_fmt) {
                    char mstr[11];
                    fmt_mode(ents[i].mode, mstr);
                    snprintf(line, sizeof(line), "%s %4u %6u %s%s",
                             mstr, ents[i].uid, (unsigned)ents[i].size,
                             ents[i].name, ents[i].is_dir ? "/" : "");
                } else {
                    snprintf(line, sizeof(line), "%s%s  %u B",
                             ents[i].is_dir ? "[D] " : "[F] ", ents[i].name, (unsigned)ents[i].size);
                }
                sb_line(&local_out, line);
            }
        }
    } else if (strcmp(cmd, "cat") == 0) {
        if (argc < 2) {
            sb_puts(&local_out, in);
        } else {
            for (int i = 1; i < argc; i++) {
                char target[VFS_PATH_MAX];
                vfs_normalize_path(st->cwd, cargv[i], target, sizeof(target));
                char *buf = (char *)kmalloc(SHELL_OUT_SZ);
                if (buf && vfs_read_file(target, buf, SHELL_OUT_SZ, NULL)) {
                    sb_puts(&local_out, buf);
                } else {
                    snprintf(line, sizeof(line), "cat: %s: No such file", cargv[i]);
                    sb_line(&local_out, line); rc = 1;
                }
                if (buf) kfree(buf);
            }
        }
    } else if (strcmp(cmd, "head") == 0 || strcmp(cmd, "tail") == 0) {
        int nlines = 10;
        const char *fpath = NULL;
        for (int i = 1; i < argc; i++) {
            if (strcmp(cargv[i], "-n") == 0 && i + 1 < argc) nlines = atoi(cargv[++i]);
            else fpath = cargv[i];
        }
        char *src = (char *)kmalloc(SHELL_OUT_SZ);
        if (src) {
            if (fpath) {
                char t[VFS_PATH_MAX];
                vfs_normalize_path(st->cwd, fpath, t, sizeof(t));
                if (!vfs_read_file(t, src, SHELL_OUT_SZ, NULL)) { sb_line(&local_out, "file not found"); rc = 1; kfree(src); src = NULL; }
            } else {
                strncpy(src, in, SHELL_OUT_SZ - 1); src[SHELL_OUT_SZ - 1] = '\0';
            }
            if (src) {
                if (strcmp(cmd, "head") == 0) {
                    int cnt = 0; const char *p = src;
                    while (*p && cnt < nlines) {
                        const char *nl = strchr(p, '\n');
                        if (nl) { sb_append(&local_out, p, (size_t)(nl - p + 1)); p = nl + 1; }
                        else { sb_line(&local_out, p); break; }
                        cnt++;
                    }
                } else {
                    int total = 0;
                    for (const char *p = src; *p; p++) if (*p == '\n') total++;
                    int skip = MAX(0, total - nlines), cur = 0;
                    const char *p = src;
                    while (*p && cur < skip) { if (*p++ == '\n') cur++; }
                    sb_puts(&local_out, p);
                }
                kfree(src);
            }
        }
    } else if (strcmp(cmd, "grep") == 0 && argc > 1) {
        const char *pat = cargv[1];
        char *src = (char *)kmalloc(SHELL_OUT_SZ);
        if (src) {
            if (argc > 2) {
                char t[VFS_PATH_MAX];
                vfs_normalize_path(st->cwd, cargv[2], t, sizeof(t));
                if (!vfs_read_file(t, src, SHELL_OUT_SZ, NULL)) src[0] = '\0';
            } else {
                strncpy(src, in, SHELL_OUT_SZ - 1); src[SHELL_OUT_SZ - 1] = '\0';
            }
            bool matched = false;
            char *p = src;
            while (*p) {
                char *nl = strchr(p, '\n');
                if (nl) *nl = '\0';
                if (strstr(p, pat) != NULL) { sb_line(&local_out, p); matched = true; }
                if (!nl) break;
                p = nl + 1;
            }
            rc = matched ? 0 : 1;
            kfree(src);
        }
    } else if (strcmp(cmd, "wc") == 0) {
        char *src = (char *)kmalloc(SHELL_OUT_SZ);
        if (src) {
            if (argc > 1 && cargv[1][0] != '-') {
                char t[VFS_PATH_MAX];
                vfs_normalize_path(st->cwd, cargv[1], t, sizeof(t));
                if (!vfs_read_file(t, src, SHELL_OUT_SZ, NULL)) src[0] = '\0';
            } else {
                strncpy(src, in, SHELL_OUT_SZ - 1); src[SHELL_OUT_SZ - 1] = '\0';
            }
            int lines = 0, words = 0, bytes = (int)strlen(src);
            bool in_w = false;
            for (const char *p = src; *p; p++) {
                if (*p == '\n') lines++;
                if (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') in_w = false;
                else if (!in_w) { in_w = true; words++; }
            }
            snprintf(line, sizeof(line), "  %d  %d  %d", lines, words, bytes);
            sb_line(&local_out, line);
            kfree(src);
        }
    } else if (strcmp(cmd, "touch") == 0 && argc > 1) {
        char t[VFS_PATH_MAX]; vfs_normalize_path(st->cwd, cargv[1], t, sizeof(t));
        if (!vfs_create_file(t)) { sb_line(&local_out, "touch: failed"); rc = 1; }
    } else if (strcmp(cmd, "mkdir") == 0 && argc > 1) {
        char t[VFS_PATH_MAX]; vfs_normalize_path(st->cwd, cargv[1], t, sizeof(t));
        if (!vfs_mkdir(t)) { sb_line(&local_out, "mkdir: failed"); rc = 1; }
    } else if (strcmp(cmd, "cp") == 0 && argc > 2) {
        char s1[VFS_PATH_MAX], s2[VFS_PATH_MAX];
        vfs_normalize_path(st->cwd, cargv[1], s1, sizeof(s1));
        vfs_normalize_path(st->cwd, cargv[2], s2, sizeof(s2));
        if (!vfs_copy_file(s1, s2)) { sb_line(&local_out, "cp: failed"); rc = 1; }
    } else if (strcmp(cmd, "mv") == 0 && argc > 2) {
        char s1[VFS_PATH_MAX], s2[VFS_PATH_MAX];
        vfs_normalize_path(st->cwd, cargv[1], s1, sizeof(s1));
        vfs_normalize_path(st->cwd, cargv[2], s2, sizeof(s2));
        if (!vfs_rename(s1, s2)) { sb_line(&local_out, "mv: failed"); rc = 1; }
    } else if (strcmp(cmd, "rm") == 0 && argc > 1) {
        char t[VFS_PATH_MAX]; vfs_normalize_path(st->cwd, cargv[1], t, sizeof(t));
        if (!vfs_delete(t)) { sb_line(&local_out, "rm: failed"); rc = 1; }
    } else if (strcmp(cmd, "chmod") == 0 && argc > 2) {
        char t[VFS_PATH_MAX]; vfs_normalize_path(st->cwd, cargv[2], t, sizeof(t));
        if (!vfs_chmod(t, parse_octal(cargv[1]))) { sb_line(&local_out, "chmod: failed"); rc = 1; }
    } else if (strcmp(cmd, "stat") == 0 && argc > 1) {
        struct unix_stat ust;
        if (unix_stat(cargv[1], &ust) == 0) {
            char mstr[11]; fmt_mode(ust.st_mode, mstr);
            snprintf(line, sizeof(line), "Inode: %u  Mode: %s (%04o)  Size: %llu B",
                     ust.st_ino, mstr, (unsigned)(ust.st_mode & 0777U), (unsigned long long)ust.st_size);
            sb_line(&local_out, line);
        } else { sb_line(&local_out, "stat: not found"); rc = 1; }
    } else if (strcmp(cmd, "file") == 0 && argc > 1) {
        char t[VFS_PATH_MAX]; vfs_normalize_path(st->cwd, cargv[1], t, sizeof(t));
        vfs_node_t *n = vfs_resolve(t);
        if (!n) { sb_line(&local_out, "not found"); rc = 1; }
        else if (n->is_dir) sb_line(&local_out, "directory");
        else if (S_ISCHR(n->mode)) sb_line(&local_out, "character special device");
        else {
            elf_info_t ei;
            if (elf_inspect(n->data, n->size, &ei)) {
                snprintf(line, sizeof(line), "ELF 64-bit executable, entry=0x%llx", (unsigned long long)ei.entry);
                sb_line(&local_out, line);
            } else if (elf_is_script(n->data, n->size)) {
                sb_line(&local_out, "POSIX shell script (#!/bin/sh)");
            } else sb_line(&local_out, "ASCII text / data");
        }
    } else if (strcmp(cmd, "find") == 0) {
        char t[VFS_PATH_MAX];
        vfs_normalize_path(st->cwd, argc > 1 ? cargv[1] : st->cwd, t, sizeof(t));
        if (vfs_resolve(t)) find_recursive(t, &local_out, 0);
        else { sb_line(&local_out, "find: not found"); rc = 1; }
    } else if (strcmp(cmd, "df") == 0) {
        size_t nodes = 0, bytes = 0; vfs_get_stats(&nodes, &bytes);
        snprintf(line, sizeof(line), "ramfs   %u nodes   %u bytes used   / (100%% RAM)",
                 (unsigned)nodes, (unsigned)bytes);
        sb_line(&local_out, line);
    } else if (strcmp(cmd, "free") == 0) {
        pmm_stats_t pm; heap_stats_t hp;
        pmm_get_stats(&pm); heap_get_stats(&hp);
        snprintf(line, sizeof(line), "RAM : %lluK total | %lluK used | %lluK free",
                 (unsigned long long)(pm.total_bytes / 1024ULL),
                 (unsigned long long)(pm.used_bytes / 1024ULL),
                 (unsigned long long)(pm.free_bytes / 1024ULL));
        sb_line(&local_out, line);
        snprintf(line, sizeof(line), "Heap: %zuK total | %zuK used | %zu blocks",
                 hp.total_bytes / 1024, hp.used_bytes / 1024, hp.block_count);
        sb_line(&local_out, line);
    } else if (strcmp(cmd, "ps") == 0) {
        task_t list[MAX_TASKS]; int n = task_list(list, MAX_TASKS);
        sb_line(&local_out, "PID  STATE    TICKS   NAME");
        for (int i = 0; i < n; i++) {
            snprintf(line, sizeof(line), "%-4u %-8s %-7llu %s",
                     list[i].pid, task_state_name(list[i].state),
                     (unsigned long long)list[i].ticks_run, list[i].name);
            sb_line(&local_out, line);
        }
    } else if (strcmp(cmd, "lspci") == 0) {
        size_t cnt = pci_get_device_count();
        for (size_t i = 0; i < cnt; i++) {
            const pci_device_t *d = pci_get_device(i);
            snprintf(line, sizeof(line), "%02x:%02x.%x %04x:%04x %-12s %s",
                     d->bus, d->slot, d->func, d->vendor_id, d->device_id,
                     pci_vendor_name(d->vendor_id), pci_class_name(d->class_code, d->subclass));
            sb_line(&local_out, line);
        }
    } else if (strcmp(cmd, "date") == 0) {
        rtc_time_t t; rtc_read(&t);
        snprintf(line, sizeof(line), "%04u-%02u-%02u %02u:%02u:%02u UTC",
                 t.year, t.month, t.day, t.hour, t.minute, t.second);
        sb_line(&local_out, line);
    } else if (strcmp(cmd, "uptime") == 0) {
        uint64_t ms = pit_get_uptime_ms();
        snprintf(line, sizeof(line), "up %llu s (%llu ticks)",
                 (unsigned long long)(ms / 1000ULL), (unsigned long long)pit_get_ticks());
        sb_line(&local_out, line);
    } else if (strcmp(cmd, "posix-test") == 0) {
        char rep[128];
        rc = unix_run_selftest(rep, sizeof(rep)) ? 0 : 1;
        sb_line(&local_out, rep);
    } else if (strcmp(cmd, "sh") == 0 && argc > 1) {
        char t[VFS_PATH_MAX]; vfs_normalize_path(st->cwd, cargv[1], t, sizeof(t));
        char *script = (char *)kmalloc(SHELL_OUT_SZ);
        if (script && vfs_read_file(t, script, SHELL_OUT_SZ, NULL)) {
            char *p = script;
            while (*p) {
                char *nl = strchr(p, '\n');
                if (nl) *nl = '\0';
                while (*p == ' ' || *p == '\t') p++;
                if (*p && *p != '#') exec_line(st, p);
                if (!nl) break;
                p = nl + 1;
            }
            kfree(script);
        } else {
            sb_line(&local_out, "sh: script not found"); rc = 1;
            if (script) kfree(script);
        }
    } else if (strcmp(cmd, "ifconfig") == 0 || strcmp(cmd, "ip") == 0) {
        char buf[512];
        if (vfs_read_file("/proc/net", buf, sizeof(buf), NULL)) sb_puts(&local_out, buf);
    } else if (strcmp(cmd, "dhcp") == 0) {
        if (net_dhcp_acquire()) sb_line(&local_out, "DHCP lease acquired.");
        else { sb_line(&local_out, "DHCP failed / timed out."); rc = 1; }
    } else if (strcmp(cmd, "arp") == 0) {
        arp_entry_t tab[ARP_CACHE_MAX];
        int n = arp_get_table(tab, ARP_CACHE_MAX);
        if (n == 0) sb_line(&local_out, "(ARP cache empty)");
        for (int i = 0; i < n; i++) {
            char ip[20]; net_ip_to_str(tab[i].ip, ip, sizeof(ip));
            snprintf(line, sizeof(line), "%-16s %02x:%02x:%02x:%02x:%02x:%02x",
                     ip, tab[i].mac[0], tab[i].mac[1], tab[i].mac[2],
                     tab[i].mac[3], tab[i].mac[4], tab[i].mac[5]);
            sb_line(&local_out, line);
        }
    } else if (strcmp(cmd, "nslookup") == 0 && argc > 1) {
        uint32_t ip = 0;
        if (net_dns_resolve(cargv[1], &ip)) {
            char sip[20]; net_ip_to_str(ip, sip, sizeof(sip));
            snprintf(line, sizeof(line), "%s -> %s", cargv[1], sip);
            sb_line(&local_out, line);
            klog("[NET] nslookup %s -> %s", cargv[1], sip);
        } else {
            snprintf(line, sizeof(line), "nslookup: failed to resolve %s", cargv[1]);
            sb_line(&local_out, line); rc = 1;
        }
    } else if (strcmp(cmd, "ping") == 0 && argc > 1) {
        int count = (argc > 2) ? CLAMP(atoi(cargv[2]), 1, 8) : 3;
        uint32_t ip = 0;
        if (!net_dns_resolve(cargv[1], &ip)) {
            sb_line(&local_out, "ping: unknown host"); rc = 1;
        } else {
            char sip[20]; net_ip_to_str(ip, sip, sizeof(sip));
            int ok_cnt = 0;
            for (int seq = 1; seq <= count; seq++) {
                uint32_t rtt = 0;
                if (net_ping(ip, (uint16_t)seq, &rtt, 1500)) {
                    snprintf(line, sizeof(line), "Reply from %s: seq=%d time=%ums", sip, seq, rtt);
                    ok_cnt++;
                } else {
                    snprintf(line, sizeof(line), "Request timeout for seq=%d", seq);
                }
                sb_line(&local_out, line);
            }
            klog("[NET] ping %s ip=%s ok=%d/%d", cargv[1], sip, ok_cnt, count);
            rc = (ok_cnt > 0) ? 0 : 1;
        }
    } else if (strcmp(cmd, "curl") == 0 || strcmp(cmd, "wget") == 0) {
        bool head_only = false;
        const char *url = NULL;
        const char *save_path = NULL;
        for (int i = 1; i < argc; i++) {
            if (strcmp(cargv[i], "-I") == 0) head_only = true;
            else if (strcmp(cargv[i], "-o") == 0 && i + 1 < argc) save_path = cargv[++i];
            else if (!url) url = cargv[i];
            else if (strcmp(cmd, "wget") == 0 && !save_path) save_path = cargv[i];
        }
        if (!url) { sb_line(&local_out, "usage: curl [-I] [-o file] <url>"); rc = 1; }
        else {
            http_response_t resp;
            if (!http_get(url, &resp, head_only)) {
                snprintf(line, sizeof(line), "curl: %s", resp.error);
                sb_line(&local_out, line);
                klog("[NET] curl %s FAILED err=%s", url, resp.error);
                rc = 1;
            } else {
                char sip[20]; net_ip_to_str(resp.resolved_ip, sip, sizeof(sip));
                klog("[NET] curl %s status=%d bytes=%u ip=%s",
                     resp.final_url, resp.status_code, (unsigned)resp.body_len, sip);
                if (resp.body && strstr(resp.body, "Example Domain") != NULL) {
                    klog("[NET] curl verified body contains 'Example Domain'");
                }
                if (save_path && resp.body) {
                    char t[VFS_PATH_MAX]; vfs_normalize_path(st->cwd, save_path, t, sizeof(t));
                    vfs_write_file(t, resp.body, MIN(resp.body_len, (size_t)VFS_MAX_FILE_SIZE));
                    snprintf(line, sizeof(line), "HTTP %d -> saved %u bytes to %s",
                             resp.status_code, (unsigned)resp.body_len, t);
                    sb_line(&local_out, line);
                } else if (head_only) {
                    sb_puts(&local_out, resp.headers);
                } else if (resp.body) {
                    snprintf(line, sizeof(line), "HTTP %d (%s, %u B, %ums)",
                             resp.status_code, sip, (unsigned)resp.body_len, resp.elapsed_ms);
                    sb_line(&local_out, line);
                    sb_append(&local_out, resp.body, MIN(resp.body_len, (size_t)600));
                    sb_append(&local_out, "\n", 1);
                }
            }
            http_response_free(&resp);
        }
    } else if (strcmp(cmd, "netstat") == 0) {
        tcp_sock_info_t socks[MAX_TCP_CONNS];
        int n = tcp_list_sockets(socks, MAX_TCP_CONNS);
        sb_line(&local_out, "PROTO  LOCAL            REMOTE           STATE");
        for (int i = 0; i < n; i++) {
            char lip[20], rip[20];
            net_ip_to_str(socks[i].local_ip, lip, sizeof(lip));
            net_ip_to_str(socks[i].remote_ip, rip, sizeof(rip));
            snprintf(line, sizeof(line), "TCP    %s:%-5u  %s:%-5u  %s",
                     lip, socks[i].local_port, rip, socks[i].remote_port, socks[i].state);
            sb_line(&local_out, line);
        }
        if (n == 0) sb_line(&local_out, "(no active TCP sockets)");
    } else if (strcmp(cmd, "calc") == 0 && argc > 1) {
        char expr[64] = "", res[64];
        for (int i = 1; i < argc; i++) { strncat(expr, cargv[i], 20); strcat(expr, " "); }
        if (eval_calc_expr(expr, res, sizeof(res))) sb_line(&local_out, res);
        else { sb_line(&local_out, "usage: calc <int> <op> <int>"); rc = 1; }
    } else if (strcmp(cmd, "open") == 0 && argc > 1) {
        if (strcasecmp(cargv[1], "browser") == 0) app_browser_open_url(argc > 2 ? cargv[2] : NULL);
        else if (strcasecmp(cargv[1], "files") == 0) wm_open_app(APP_FILES);
        else if (strcasecmp(cargv[1], "notes") == 0) wm_open_app(APP_NOTES);
        else if (strcasecmp(cargv[1], "calc") == 0) wm_open_app(APP_CALC);
        else if (strcasecmp(cargv[1], "system") == 0 || strcasecmp(cargv[1], "sysmon") == 0) wm_open_app(APP_SYSMON);
        else if (strcasecmp(cargv[1], "paint") == 0) wm_open_app(APP_PAINT);
        else if (strcasecmp(cargv[1], "settings") == 0) wm_open_app(APP_SETTINGS);
        else if (strcasecmp(cargv[1], "terminal") == 0) wm_open_app(APP_TERMINAL);
        else { sb_line(&local_out, "open: browser,files,notes,calc,system,paint,settings"); rc = 1; }
    } else if (strcmp(cmd, "reboot") == 0) {
        power_reboot();
    } else if (strcmp(cmd, "shutdown") == 0) {
        power_shutdown();
    } else {
        /* Execute shebang script if path resolves */
        char t[VFS_PATH_MAX];
        vfs_normalize_path(st->cwd, cmd, t, sizeof(t));
        vfs_node_t *n = vfs_resolve(t);
        if (n && !n->is_dir && elf_is_script(n->data, n->size)) {
            char *script = (char *)kmalloc(SHELL_OUT_SZ);
            if (script && vfs_read_file(t, script, SHELL_OUT_SZ, NULL)) {
                char *p = script;
                while (*p) {
                    char *nl = strchr(p, '\n');
                    if (nl) *nl = '\0';
                    while (*p == ' ' || *p == '\t') p++;
                    if (*p && *p != '#') exec_line(st, p);
                    if (!nl) break;
                    p = nl + 1;
                }
                kfree(script);
            }
        } else {
            snprintf(line, sizeof(line), "msh: %s: command not found", cmd);
            sb_line(&local_out, line);
            rc = 127;
        }
    }

    if (out_file && redir_buf) {
        char t[VFS_PATH_MAX];
        vfs_normalize_path(st->cwd, out_file, t, sizeof(t));
        if (append) vfs_append_file(t, redir_buf, local_out.len);
        else vfs_write_file(t, redir_buf, local_out.len);
        kfree(redir_buf);
    } else if (out_file == NULL) {
        out->len = local_out.len;
    }

    if (in_alloc) kfree(in_alloc);
    return rc;
}

static void exec_pipeline(term_state_t *st, const char *segment) {
    char expanded[TERM_INPUT * 2];
    expand_vars(segment, expanded, sizeof(expanded));

    char *stages[6];
    int nstages = 0;
    char *p = expanded;
    bool in_q = false;
    stages[nstages++] = p;
    while (*p && nstages < 6) {
        if (*p == '"' || *p == '\'') in_q = !in_q;
        else if (!in_q && *p == '|') {
            *p++ = '\0';
            stages[nstages++] = p;
            continue;
        }
        p++;
    }

    char *prev_buf = (char *)kmalloc(SHELL_OUT_SZ);
    char *cur_buf  = (char *)kmalloc(SHELL_OUT_SZ);
    if (!prev_buf || !cur_buf) {
        if (prev_buf) kfree(prev_buf);
        if (cur_buf) kfree(cur_buf);
        return;
    }
    prev_buf[0] = '\0';
    bool want_clear = false;
    int rc = 0;

    for (int i = 0; i < nstages; i++) {
        cur_buf[0] = '\0';
        sbuf_t sb = { cur_buf, 0, SHELL_OUT_SZ };
        rc = exec_stage(st, stages[i], (i > 0) ? prev_buf : NULL, &sb, &want_clear);
        char *tmp = prev_buf; prev_buf = cur_buf; cur_buf = tmp;
    }

    if (want_clear) { st->line_count = 0; st->head = 0; }
    else if (prev_buf[0]) {
        term_print(st, prev_buf, rc == 0 ? 0xFFE2E8F0 : 0xFFF87171);
    }

    st->last_rc = rc;
    char rc_str[12];
    snprintf(rc_str, sizeof(rc_str), "%d", rc);
    unix_setenv("?", rc_str);

    kfree(prev_buf);
    kfree(cur_buf);
}

static void exec_line(term_state_t *st, const char *raw) {
    char copy[TERM_INPUT];
    strncpy(copy, raw, sizeof(copy) - 1);
    copy[sizeof(copy) - 1] = '\0';

    char *p = copy;
    bool prev_is_and = false;
    while (*p) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;

        char *start = p;
        bool in_q = false;
        bool next_and = false;
        while (*p) {
            if (*p == '"' || *p == '\'') in_q = !in_q;
            else if (!in_q && *p == ';') { *p++ = '\0'; break; }
            else if (!in_q && *p == '&' && *(p + 1) == '&') { *p = '\0'; p += 2; next_and = true; break; }
            p++;
        }

        if (!prev_is_and || st->last_rc == 0) {
            exec_pipeline(st, start);
        }
        prev_is_and = next_and;
    }
}

static void term_submit(term_state_t *st, const char *raw) {
    const char *s = raw;
    while (*s == ' ') s++;
    if (!*s) return;

    char echo[TERM_COLS];
    snprintf(echo, sizeof(echo), "miguel@os:%s$ %s", st->cwd, s);
    term_push_line(st, echo, 0xFF34D399);
    klog("[TERM] exec: %s", s);

    if (st->hist_count < TERM_HIST) {
        strncpy(st->history[st->hist_count++], s, TERM_INPUT - 1);
    } else {
        for (int i = 0; i < TERM_HIST - 1; i++) strcpy(st->history[i], st->history[i + 1]);
        strncpy(st->history[TERM_HIST - 1], s, TERM_INPUT - 1);
    }
    st->hist_pos = st->hist_count;

    exec_line(st, s);
}

static void term_draw(window_t *win, int cx, int cy, int cw, int ch) {
    term_state_t *st = (term_state_t *)win->state;
    if (!st) return;

    gfx_fill_rect(cx, cy, cw, ch, 0xFF0A0F1A);

    int pad_x = 8, pad_y = 6;
    int vis_rows = MAX(2, (ch - pad_y * 2) / FONT_H);
    int hist_rows = vis_rows - 1;
    int start_offset = (st->line_count > hist_rows) ? (st->line_count - hist_rows) : 0;
    int draw_y = cy + pad_y;

    for (int i = start_offset; i < st->line_count; i++) {
        int idx = (st->head + i) % TERM_LINES;
        gfx_draw_text_clipped(cx + pad_x, draw_y, cw - pad_x * 2, st->lines[idx], st->colors[idx]);
        draw_y += FONT_H;
    }

    char prompt[TERM_COLS + TERM_INPUT];
    snprintf(prompt, sizeof(prompt), "miguel@os:%s$ %s", st->cwd, st->input);
    gfx_draw_text_clipped(cx + pad_x, draw_y, cw - pad_x * 2 - 10, prompt, 0xFF38BDF8);

    if (win->focused && ((pit_get_ticks() / 35) & 1) == 0) {
        int cur_x = cx + pad_x + (int)strlen(prompt) * FONT_W;
        if (cur_x + 8 < cx + cw) {
            gfx_fill_rect(cur_x, draw_y + 2, 7, 13, 0xFF34D399);
        }
    }
}

static void term_key(window_t *win, const key_event_t *ev) {
    term_state_t *st = (term_state_t *)win->state;
    if (!st || !ev->pressed) return;

    if (ev->keycode == KEY_ENTER) {
        term_submit(st, st->input);
        st->input[0] = '\0';
        st->input_len = 0;
    } else if (ev->keycode == KEY_BACKSPACE) {
        if (st->input_len > 0) st->input[--st->input_len] = '\0';
    } else if (ev->keycode == KEY_UP) {
        if (st->hist_count > 0 && st->hist_pos > 0) {
            st->hist_pos--;
            strncpy(st->input, st->history[st->hist_pos], TERM_INPUT - 1);
            st->input_len = (int)strlen(st->input);
        }
    } else if (ev->keycode == KEY_DOWN) {
        if (st->hist_pos + 1 < st->hist_count) {
            st->hist_pos++;
            strncpy(st->input, st->history[st->hist_pos], TERM_INPUT - 1);
            st->input_len = (int)strlen(st->input);
        } else {
            st->hist_pos = st->hist_count;
            st->input[0] = '\0';
            st->input_len = 0;
        }
    } else if ((ev->modifiers & MOD_CTRL) && (ev->keycode == 'l' || ev->keycode == 'L')) {
        st->line_count = 0; st->head = 0;
    } else if (ev->ascii >= 0x20 && ev->ascii <= 0x7E) {
        if (st->input_len < TERM_INPUT - 1) {
            st->input[st->input_len++] = ev->ascii;
            st->input[st->input_len] = '\0';
        }
    }
}

window_t *app_terminal_open(int x, int y, int w, int h) {
    term_state_t *st = (term_state_t *)kcalloc(1, sizeof(term_state_t));
    if (!st) return NULL;
    strcpy(st->cwd, "/home/miguel");

    window_t *win = wm_create_window(APP_TERMINAL, "Terminal", ICON_TERMINAL, x, y, w, h);
    if (!win) { kfree(st); return NULL; }
    win->state   = st;
    win->on_draw = term_draw;
    win->on_key  = term_key;

    term_cmd_sysinfo(st);
    return win;
}
