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
#include "task.h"
#include "power.h"
#include "fb.h"
#include "string.h"
#include "serial.h"

#define TERM_LINES   80
#define TERM_COLS    80
#define TERM_HIST    16
#define TERM_INPUT   128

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
} term_state_t;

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
        if (*p == '\n') {
            buf[bi] = '\0';
            term_push_line(st, buf, color);
            bi = 0;
        } else {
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
    uint64_t up_s = pit_get_uptime_ms() / 1000ULL;
    char line[TERM_COLS];

    term_push_line(st, "   __  __ _                  _    ___  ____  ", 0xFF38BDF8);
    term_push_line(st, "  |  \\/  (_) __ _ _   _  ___| |  / _ \\/ ___| ", 0xFF38BDF8);
    term_push_line(st, "  | |\\/| | |/ _` | | | |/ _ \\ | | | | \\___ \\ ", 0xFF7DD3FC);
    term_push_line(st, "  | |  | | | (_| | |_| |  __/ | | |_| |___) |", 0xFF0EA5E9);
    term_push_line(st, "  |_|  |_|_|\\__, |\\__,_|\\___|_|  \\___/|____/ ", 0xFF0284C7);
    term_push_line(st, "            |___/     v1.0.0 (x86_64)        ", 0xFF64748B);
    term_push_line(st, "", 0xFFFFFFFF);
    term_push_line(st, "  OS      : Miguel OS 1.0.0 (Apache-2.0)", 0xFFE2E8F0);
    term_push_line(st, "  Kernel  : MiguelKernel 1.0.0 (x86_64)", 0xFFE2E8F0);
    snprintf(line, sizeof(line), "  CPU     : %s", cpu->brand);
    term_push_line(st, line, 0xFFE2E8F0);
    snprintf(line, sizeof(line), "  Memory  : %llu MiB / %llu MiB usable",
             (unsigned long long)(pm.used_bytes / (1024ULL * 1024ULL)),
             (unsigned long long)(pm.total_bytes / (1024ULL * 1024ULL)));
    term_push_line(st, line, 0xFFE2E8F0);
    snprintf(line, sizeof(line), "  Display : %ux%ux%u (double-buffered)",
             fb_width(), fb_height(), (unsigned)fb_get_info()->bpp);
    term_push_line(st, line, 0xFFE2E8F0);
    snprintf(line, sizeof(line), "  Uptime  : %llus   Shell: msh 1.0", (unsigned long long)up_s);
    term_push_line(st, line, 0xFF94A3B8);
    term_push_line(st, "  Type 'help' for all available commands.", 0xFF34D399);
}

static bool eval_calc_expr(const char *expr, char *out, size_t out_sz) {
    while (*expr == ' ') expr++;
    bool neg1 = false;
    if (*expr == '-') { neg1 = true; expr++; }
    int64_t a = 0;
    bool got_a = false;
    while (*expr >= '0' && *expr <= '9') { a = a * 10 + (*expr++ - '0'); got_a = true; }
    if (neg1) a = -a;
    while (*expr == ' ') expr++;
    char op = *expr++;
    while (*expr == ' ') expr++;
    bool neg2 = false;
    if (*expr == '-') { neg2 = true; expr++; }
    int64_t b = 0;
    bool got_b = false;
    while (*expr >= '0' && *expr <= '9') { b = b * 10 + (*expr++ - '0'); got_b = true; }
    if (neg2) b = -b;
    if (!got_a || !got_b) return false;

    int64_t res = 0;
    switch (op) {
        case '+': res = a + b; break;
        case '-': res = a - b; break;
        case '*': res = a * b; break;
        case '/':
            if (b == 0) { snprintf(out, out_sz, "Error: divide by zero"); return true; }
            res = a / b; break;
        case '%':
            if (b == 0) { snprintf(out, out_sz, "Error: modulo by zero"); return true; }
            res = a % b; break;
        default: return false;
    }
    snprintf(out, out_sz, "%lld", (long long)res);
    return true;
}

static void term_exec(term_state_t *st, const char *raw) {
    char cmdline[TERM_INPUT];
    strncpy(cmdline, raw, sizeof(cmdline) - 1);
    cmdline[sizeof(cmdline) - 1] = '\0';

    /* Trim leading/trailing spaces */
    char *s = cmdline;
    while (*s == ' ') s++;
    size_t len = strlen(s);
    while (len > 0 && s[len - 1] == ' ') s[--len] = '\0';
    if (len == 0) return;

    char prompt_echo[TERM_COLS];
    snprintf(prompt_echo, sizeof(prompt_echo), "miguel@os:%s$ %s", st->cwd, s);
    term_push_line(st, prompt_echo, 0xFF34D399);
    klog("[TERM] exec: %s", s);

    if (st->hist_count < TERM_HIST) {
        strncpy(st->history[st->hist_count++], s, TERM_INPUT - 1);
    } else {
        for (int i = 0; i < TERM_HIST - 1; i++) {
            strcpy(st->history[i], st->history[i + 1]);
        }
        strncpy(st->history[TERM_HIST - 1], s, TERM_INPUT - 1);
    }
    st->hist_pos = st->hist_count;

    char *arg = strchr(s, ' ');
    if (arg) {
        *arg++ = '\0';
        while (*arg == ' ') arg++;
    } else {
        arg = "";
    }

    if (strcmp(s, "help") == 0) {
        term_push_line(st, "Commands:", 0xFF38BDF8);
        term_push_line(st, "  help  sysinfo/neofetch  uname  date  uptime  clear", 0xFFE2E8F0);
        term_push_line(st, "  ls  cd <dir>  pwd  cat <file>  touch <f>  mkdir <d>", 0xFFE2E8F0);
        term_push_line(st, "  write <file> <text>  rm <path>  echo <text>", 0xFFE2E8F0);
        term_push_line(st, "  free  ps  lspci  calc <a op b>  open <app>", 0xFFE2E8F0);
        term_push_line(st, "  reboot  shutdown", 0xFFE2E8F0);
    } else if (strcmp(s, "clear") == 0) {
        st->line_count = 0;
        st->head = 0;
    } else if (strcmp(s, "neofetch") == 0 || strcmp(s, "sysinfo") == 0) {
        term_cmd_sysinfo(st);
    } else if (strcmp(s, "uname") == 0) {
        if (strcmp(arg, "-a") == 0) {
            term_push_line(st, "MiguelOS miguel 1.0.0 MiguelKernel x86_64 Apache-2.0", 0xFFE2E8F0);
        } else {
            term_push_line(st, "MiguelOS", 0xFFE2E8F0);
        }
    } else if (strcmp(s, "pwd") == 0) {
        term_push_line(st, st->cwd, 0xFFE2E8F0);
    } else if (strcmp(s, "echo") == 0) {
        term_push_line(st, arg, 0xFFE2E8F0);
    } else if (strcmp(s, "cd") == 0) {
        char target[VFS_PATH_MAX];
        vfs_normalize_path(st->cwd, arg[0] ? arg : "/home/miguel", target, sizeof(target));
        vfs_node_t *n = vfs_resolve(target);
        if (n && n->is_dir) {
            strncpy(st->cwd, target, sizeof(st->cwd) - 1);
        } else {
            term_push_line(st, "cd: directory not found", 0xFFF87171);
        }
    } else if (strcmp(s, "ls") == 0) {
        char target[VFS_PATH_MAX];
        vfs_normalize_path(st->cwd, arg[0] ? arg : st->cwd, target, sizeof(target));
        vfs_dirent_t ents[32];
        int cnt = vfs_list_dir(target, ents, 32);
        if (cnt < 0) {
            term_push_line(st, "ls: not a directory", 0xFFF87171);
        } else if (cnt == 0) {
            term_push_line(st, "(empty)", 0xFF94A3B8);
        } else {
            for (int i = 0; i < cnt; i++) {
                char line[TERM_COLS];
                if (ents[i].is_dir) {
                    snprintf(line, sizeof(line), "[DIR]  %s/", ents[i].name);
                    term_push_line(st, line, 0xFFFBBF24);
                } else {
                    snprintf(line, sizeof(line), "[FILE] %-24s %u B", ents[i].name, (unsigned)ents[i].size);
                    term_push_line(st, line, 0xFFE2E8F0);
                }
            }
        }
    } else if (strcmp(s, "cat") == 0) {
        if (!arg[0]) {
            term_push_line(st, "usage: cat <file>", 0xFFFBBF24);
        } else {
            char target[VFS_PATH_MAX];
            vfs_normalize_path(st->cwd, arg, target, sizeof(target));
            char buf[2048];
            if (vfs_read_file(target, buf, sizeof(buf), NULL)) {
                term_print(st, buf, 0xFFE2E8F0);
            } else {
                term_push_line(st, "cat: file not found", 0xFFF87171);
            }
        }
    } else if (strcmp(s, "touch") == 0) {
        char target[VFS_PATH_MAX];
        vfs_normalize_path(st->cwd, arg, target, sizeof(target));
        if (!arg[0] || !vfs_create_file(target)) {
            term_push_line(st, "touch: failed", 0xFFF87171);
        }
    } else if (strcmp(s, "mkdir") == 0) {
        char target[VFS_PATH_MAX];
        vfs_normalize_path(st->cwd, arg, target, sizeof(target));
        if (!arg[0] || !vfs_mkdir(target)) {
            term_push_line(st, "mkdir: failed", 0xFFF87171);
        }
    } else if (strcmp(s, "write") == 0) {
        char *sp = strchr(arg, ' ');
        if (!sp) {
            term_push_line(st, "usage: write <file> <text>", 0xFFFBBF24);
        } else {
            *sp++ = '\0';
            char target[VFS_PATH_MAX];
            vfs_normalize_path(st->cwd, arg, target, sizeof(target));
            if (vfs_write_file(target, sp, strlen(sp))) {
                term_push_line(st, "wrote file.", 0xFF34D399);
            } else {
                term_push_line(st, "write: failed", 0xFFF87171);
            }
        }
    } else if (strcmp(s, "rm") == 0) {
        char target[VFS_PATH_MAX];
        vfs_normalize_path(st->cwd, arg, target, sizeof(target));
        if (!arg[0] || !vfs_delete(target)) {
            term_push_line(st, "rm: cannot remove path", 0xFFF87171);
        }
    } else if (strcmp(s, "free") == 0) {
        pmm_stats_t pm;
        heap_stats_t hp;
        pmm_get_stats(&pm);
        heap_get_stats(&hp);
        char line[TERM_COLS];
        snprintf(line, sizeof(line), "RAM : %llu KiB total | %llu KiB used | %llu KiB free",
                 (unsigned long long)(pm.total_bytes / 1024ULL),
                 (unsigned long long)(pm.used_bytes / 1024ULL),
                 (unsigned long long)(pm.free_bytes / 1024ULL));
        term_push_line(st, line, 0xFFE2E8F0);
        snprintf(line, sizeof(line), "Heap: %zu KiB total | %zu KiB used | %zu blocks",
                 hp.total_bytes / 1024, hp.used_bytes / 1024, hp.block_count);
        term_push_line(st, line, 0xFF7DD3FC);
    } else if (strcmp(s, "ps") == 0) {
        task_t list[MAX_TASKS];
        int n = task_list(list, MAX_TASKS);
        term_push_line(st, "PID  STATE    TICKS   NAME", 0xFF38BDF8);
        for (int i = 0; i < n; i++) {
            char line[TERM_COLS];
            snprintf(line, sizeof(line), "%-4u %-8s %-7llu %s",
                     list[i].pid, task_state_name(list[i].state),
                     (unsigned long long)list[i].ticks_run, list[i].name);
            term_push_line(st, line, 0xFFE2E8F0);
        }
    } else if (strcmp(s, "lspci") == 0) {
        size_t cnt = pci_get_device_count();
        for (size_t i = 0; i < cnt; i++) {
            const pci_device_t *d = pci_get_device(i);
            char line[TERM_COLS];
            snprintf(line, sizeof(line), "%02x:%02x.%x  %04x:%04x  %-12s %s",
                     d->bus, d->slot, d->func, d->vendor_id, d->device_id,
                     pci_vendor_name(d->vendor_id),
                     pci_class_name(d->class_code, d->subclass));
            term_push_line(st, line, 0xFFE2E8F0);
        }
    } else if (strcmp(s, "date") == 0) {
        rtc_time_t t;
        rtc_read(&t);
        char line[TERM_COLS];
        snprintf(line, sizeof(line), "%04u-%02u-%02u %02u:%02u:%02u UTC",
                 t.year, t.month, t.day, t.hour, t.minute, t.second);
        term_push_line(st, line, 0xFFE2E8F0);
    } else if (strcmp(s, "uptime") == 0) {
        uint64_t ms = pit_get_uptime_ms();
        char line[TERM_COLS];
        snprintf(line, sizeof(line), "up %llu s (%llu ticks @ %u Hz)",
                 (unsigned long long)(ms / 1000ULL),
                 (unsigned long long)pit_get_ticks(), PIT_HZ);
        term_push_line(st, line, 0xFFE2E8F0);
    } else if (strcmp(s, "calc") == 0) {
        char res[64];
        if (eval_calc_expr(arg, res, sizeof(res))) {
            term_push_line(st, res, 0xFF34D399);
        } else {
            term_push_line(st, "usage: calc <int> <+|-|*|/|%> <int>", 0xFFFBBF24);
        }
    } else if (strcmp(s, "open") == 0) {
        if (strcasecmp(arg, "files") == 0) wm_open_app(APP_FILES);
        else if (strcasecmp(arg, "notes") == 0) wm_open_app(APP_NOTES);
        else if (strcasecmp(arg, "calc") == 0) wm_open_app(APP_CALC);
        else if (strcasecmp(arg, "system") == 0 || strcasecmp(arg, "sysmon") == 0) wm_open_app(APP_SYSMON);
        else if (strcasecmp(arg, "paint") == 0) wm_open_app(APP_PAINT);
        else if (strcasecmp(arg, "settings") == 0) wm_open_app(APP_SETTINGS);
        else if (strcasecmp(arg, "terminal") == 0) wm_open_app(APP_TERMINAL);
        else term_push_line(st, "open: apps are files,notes,calc,system,paint,settings", 0xFFFBBF24);
    } else if (strcmp(s, "reboot") == 0) {
        power_reboot();
    } else if (strcmp(s, "shutdown") == 0) {
        power_shutdown();
    } else {
        char msg[TERM_COLS];
        snprintf(msg, sizeof(msg), "msh: unknown command '%s' (try 'help')", s);
        term_push_line(st, msg, 0xFFF87171);
    }
}

static void term_draw(window_t *win, int cx, int cy, int cw, int ch) {
    term_state_t *st = (term_state_t *)win->state;
    if (!st) return;

    gfx_fill_rect(cx, cy, cw, ch, 0xFF0A0F1A);

    int pad_x = 8;
    int pad_y = 6;
    int vis_rows = (ch - pad_y * 2) / FONT_H;
    if (vis_rows < 2) vis_rows = 2;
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

    /* Blinking cursor */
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
        term_exec(st, st->input);
        st->input[0] = '\0';
        st->input_len = 0;
    } else if (ev->keycode == KEY_BACKSPACE) {
        if (st->input_len > 0) {
            st->input[--st->input_len] = '\0';
        }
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
        st->line_count = 0;
        st->head = 0;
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
