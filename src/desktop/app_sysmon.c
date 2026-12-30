#include "desktop.h"
#include "gfx.h"
#include "font8x16.h"
#include "cpuid.h"
#include "pmm.h"
#include "heap.h"
#include "task.h"
#include "string.h"

static void draw_bar(int x, int y, int w, int h, int pct, uint32_t fg, const mde_palette_t *pal) {
    pct = CLAMP(pct, 0, 100);
    gfx_fill_rounded_rect(x, y, w, h, 4, pal->surface);
    gfx_draw_rounded_rect(x, y, w, h, 4, pal->border);
    int fw = ((w - 2) * pct) / 100;
    if (fw > 0) {
        gfx_fill_rounded_rect(x + 1, y + 1, fw, h - 2, 3, fg);
    }
}

static void sysmon_draw(window_t *win, int cx, int cy, int cw, int ch) {
    UNUSED(win);
    const mde_palette_t *pal = desktop_palette();
    const cpu_info_t *cpu = cpuid_get_info();
    pmm_stats_t pm;
    heap_stats_t hp;
    pmm_get_stats(&pm);
    heap_get_stats(&hp);

    gfx_fill_rect(cx, cy, cw, ch, pal->win_bg);

    /* CPU brand */
    char line[96];
    snprintf(line, sizeof(line), "CPU: %s", cpu->brand);
    gfx_draw_text_clipped(cx + 10, cy + 6, cw - 20, line, pal->accent);

    /* RAM bar */
    int ram_pct = (pm.total_bytes > 0) ? (int)((pm.used_bytes * 100ULL) / pm.total_bytes) : 0;
    int heap_pct = (hp.total_bytes > 0) ? (int)((hp.used_bytes * 100ULL) / hp.total_bytes) : 0;

    int bar_x = cx + 62;
    int bar_w = MAX(60, cw - 210);
    gfx_draw_text(cx + 10, cy + 28, "RAM", pal->text);
    draw_bar(bar_x, cy + 28, bar_w, 14, ram_pct, 0xFF38BDF8, pal);
    snprintf(line, sizeof(line), "%llu/%llu MiB",
             (unsigned long long)(pm.used_bytes / (1024ULL * 1024ULL)),
             (unsigned long long)(pm.total_bytes / (1024ULL * 1024ULL)));
    gfx_draw_text(bar_x + bar_w + 10, cy + 27, line, pal->text_dim);

    gfx_draw_text(cx + 10, cy + 49, "Heap", pal->text);
    draw_bar(bar_x, cy + 49, bar_w, 14, heap_pct, 0xFF34D399, pal);
    snprintf(line, sizeof(line), "%zu/%zu KiB", hp.used_bytes / 1024, hp.total_bytes / 1024);
    gfx_draw_text(bar_x + bar_w + 10, cy + 48, line, pal->text_dim);

    /* Rolling 60-sample activity graph */
    int gx = cx + 10, gy = cy + 72, gw = cw - 20, gh = (ch >= 220) ? 62 : 42;
    gfx_fill_rounded_rect(gx, gy, gw, gh, 6, pal->surface);
    gfx_draw_rounded_rect(gx, gy, gw, gh, 6, pal->border);
    gfx_draw_text(gx + 8, gy + 4, "Activity History", pal->text_dim);

    /* Subtle horizontal grid lines */
    gfx_fill_rect_alpha(gx + 4, gy + gh / 2, gw - 8, 1, pal->border, 120);

    uint8_t cpu_h[TELEMETRY_HIST];
    size_t hcnt = 0;
    telemetry_get_history(cpu_h, NULL, &hcnt);
    if (hcnt > 1) {
        int plot_w = gw - 16;
        int plot_h = gh - 24;
        int px0 = gx + 8;
        int py0 = gy + gh - 6;
        int prev_x = px0;
        int prev_y = py0 - (cpu_h[0] * plot_h) / 100;
        for (size_t i = 1; i < hcnt; i++) {
            int nx = px0 + (int)((i * (size_t)plot_w) / (TELEMETRY_HIST - 1));
            int ny = py0 - (cpu_h[i] * plot_h) / 100;
            gfx_draw_line(prev_x, prev_y, nx, ny, pal->accent);
            gfx_draw_line(prev_x, prev_y + 1, nx, ny + 1, 0xFF0284C7);
            prev_x = nx;
            prev_y = ny;
        }
    }

    /* Live kernel tasks table */
    int ty = gy + gh + 8;
    if (ty + 20 < cy + ch) {
        gfx_draw_text(cx + 10, ty, "PID  STATE    TICKS   TASK NAME", pal->accent);
        ty += 17;
        task_t list[MAX_TASKS];
        int n = task_list(list, MAX_TASKS);
        for (int i = 0; i < n && ty + 15 <= cy + ch; i++) {
            snprintf(line, sizeof(line), "%-4u %-8s %-7llu %s",
                     list[i].pid, task_state_name(list[i].state),
                     (unsigned long long)list[i].ticks_run, list[i].name);
            gfx_draw_text_clipped(cx + 10, ty, cw - 20, line, pal->text);
            ty += 16;
        }
    }
}

window_t *app_sysmon_open(int x, int y, int w, int h) {
    window_t *win = wm_create_window(APP_SYSMON, "System Monitor", ICON_SYSMON, x, y, w, h);
    if (!win) return NULL;
    win->on_draw = sysmon_draw;
    return win;
}
