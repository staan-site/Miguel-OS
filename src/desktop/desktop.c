#include "desktop.h"
#include "fb.h"
#include "gfx.h"
#include "font8x16.h"
#include "pmm.h"
#include "pit.h"
#include "rtc.h"
#include "mouse.h"
#include "keyboard.h"
#include "task.h"
#include "power.h"
#include "heap.h"
#include "string.h"
#include "serial.h"
#include "io.h"
#include "net.h"

static const mde_theme_t g_themes[] = {
    { "Midnight Ocean", 0xFF0A1628, 0xFF0E2A47, 0xFF0284C7, 0xFF38BDF8 },
    { "Aurora Emerald", 0xFF071A1C, 0xFF0B3B33, 0xFF059669, 0xFF34D399 },
    { "Crimson Sunset", 0xFF1A1026, 0xFF3B1730, 0xFFE11D48, 0xFFFB7185 },
    { "Graphite Pro",   0xFF111318, 0xFF1E222B, 0xFF6D28D9, 0xFFA78BFA }
};

typedef struct {
    app_type_t  app;
    int         icon_id;
    const char *label;
    const char *desc;
} desktop_entry_t;

static const desktop_entry_t g_apps[APP_COUNT] = {
    { APP_TERMINAL, ICON_TERMINAL, "Terminal",   "Unix shell & net tools" },
    { APP_BROWSER,  ICON_BROWSER,  "Browser",    "Live HTTP web browser" },
    { APP_FILES,    ICON_FILES,    "Files",      "Browse Unix FHS files" },
    { APP_NOTES,    ICON_NOTES,    "Notes",      "Multi-line text editor" },
    { APP_CALC,     ICON_CALC,     "Calculator", "Fixed-point arithmetic" },
    { APP_SYSMON,   ICON_SYSMON,   "System",     "CPU, RAM & live tasks" },
    { APP_PAINT,    ICON_PAINT,    "Paint",      "Truecolor drawing pad" },
    { APP_SETTINGS, ICON_SETTINGS, "Settings",   "Themes, net & hardware" }
};

static int           g_theme_idx = 0;
static bool          g_dark_mode = true;
static mde_palette_t g_palette;
static uint32_t     *g_wall_buf = NULL;
static bool          g_dirty = true;

static window_t g_windows[MAX_WINDOWS];
static int      g_zorder[MAX_WINDOWS];
static int      g_zcount = 0;
static int      g_next_win_id = 1;

static int      g_drag_win_idx = -1;
static int      g_drag_off_x = 0;
static int      g_drag_off_y = 0;

static int      g_selected_icon = -1;
static int      g_last_icon_click = -1;
static uint64_t g_last_icon_tick = 0;

static bool     g_start_menu_open = false;
static int32_t  g_mx = 512, g_my = 384;
static uint8_t  g_prev_btn = 0;

static void rebuild_palette(void) {
    const mde_theme_t *t = &g_themes[g_theme_idx];
    g_palette.dark   = g_dark_mode;
    g_palette.accent = t->accent;
    if (g_dark_mode) {
        g_palette.win_bg         = 0xFF131A26;
        g_palette.title_bg       = 0xFF1E293B;
        g_palette.title_inactive = 0xFF172030;
        g_palette.border         = 0xFF334155;
        g_palette.border_focus   = t->accent;
        g_palette.text           = 0xFFF1F5F9;
        g_palette.text_dim       = 0xFF94A3B8;
        g_palette.surface        = 0xFF0F172A;
        g_palette.surface_alt    = 0xFF1E293B;
    } else {
        g_palette.win_bg         = 0xFFF8FAFC;
        g_palette.title_bg       = 0xFFE2E8F0;
        g_palette.title_inactive = 0xFFCBD5E1;
        g_palette.border         = 0xFF94A3B8;
        g_palette.border_focus   = t->accent;
        g_palette.text           = 0xFF0F172A;
        g_palette.text_dim       = 0xFF475569;
        g_palette.surface        = 0xFFFFFFFF;
        g_palette.surface_alt    = 0xFFE2E8F0;
    }
}

static void render_wallpaper_cache(void) {
    if (!g_wall_buf) return;
    int fw = (int)fb_width();
    int fh = (int)fb_height();
    const mde_theme_t *t = &g_themes[g_theme_idx];

    uint32_t *bb = fb_backbuffer();
    /* Render directly into backbuffer temporarily, then copy to g_wall_buf */
    gfx_reset_clip();
    gfx_fill_gradient_v(0, 0, fw, fh, t->wall_top, t->wall_bot);

    /* Soft atmospheric diagonal glow bands (pure integer math) */
    gfx_fill_circle_alpha(fw * 3 / 4, fh / 4, MIN(fw, fh) / 2, t->wall_glow, 40);
    gfx_fill_circle_alpha(fw / 4, fh * 3 / 4, MIN(fw, fh) * 2 / 5, t->accent, 22);
    gfx_fill_circle_alpha(fw * 5 / 6, fh * 4 / 5, MIN(fw, fh) / 3, t->wall_glow, 26);

    /* Subtle geometric horizon lines for mainstream OS polish */
    for (int i = 0; i < 6; i++) {
        int y = fh / 2 + i * 36;
        gfx_fill_rect_alpha(0, y, fw, 1, 0xFFFFFFFF, (uint8_t)(8 + i));
    }

    /* Subtle dot grid accent in top-right */
    for (int gy = 36; gy < fh / 2; gy += 32) {
        for (int gx = fw / 2; gx < fw - 24; gx += 32) {
            gfx_blend_pixel(gx, gy, 0xFFFFFFFF, 18);
        }
    }

    fast_memcpy64(g_wall_buf, bb, (size_t)fw * (size_t)fh * 4);
}

void desktop_mark_dirty(void) {
    g_dirty = true;
}

const mde_palette_t *desktop_palette(void) {
    return &g_palette;
}

int desktop_theme_index(void) {
    return g_theme_idx;
}

void desktop_set_theme(int idx) {
    if (idx < 0 || idx >= (int)ARRAY_LEN(g_themes)) return;
    g_theme_idx = idx;
    rebuild_palette();
    render_wallpaper_cache();
    g_dirty = true;
}

int desktop_theme_count(void) {
    return (int)ARRAY_LEN(g_themes);
}

const mde_theme_t *desktop_get_theme(int idx) {
    if (idx < 0 || idx >= (int)ARRAY_LEN(g_themes)) return &g_themes[0];
    return &g_themes[idx];
}

bool desktop_is_dark(void) {
    return g_dark_mode;
}

void desktop_set_dark(bool dark) {
    g_dark_mode = dark;
    rebuild_palette();
    g_dirty = true;
}

static int win_slot_of(window_t *win) {
    if (!win) return -1;
    int idx = (int)(win - g_windows);
    if (idx < 0 || idx >= MAX_WINDOWS) return -1;
    return idx;
}

static void zorder_remove(int slot) {
    for (int i = 0; i < g_zcount; i++) {
        if (g_zorder[i] == slot) {
            for (int j = i; j < g_zcount - 1; j++) {
                g_zorder[j] = g_zorder[j + 1];
            }
            g_zcount--;
            return;
        }
    }
}

static void zorder_bring_front(int slot) {
    zorder_remove(slot);
    if (g_zcount < MAX_WINDOWS) {
        g_zorder[g_zcount++] = slot;
    }
}

void wm_focus_window(window_t *win) {
    int slot = win_slot_of(win);
    if (slot < 0 || !g_windows[slot].visible) return;
    for (int i = 0; i < MAX_WINDOWS; i++) {
        g_windows[i].focused = false;
    }
    g_windows[slot].minimized = false;
    g_windows[slot].focused = true;
    zorder_bring_front(slot);
    g_dirty = true;
}

window_t *wm_create_window(app_type_t app, const char *title, int icon_id,
                           int x, int y, int w, int h) {
    int slot = -1;
    for (int i = 0; i < MAX_WINDOWS; i++) {
        if (!g_windows[i].visible) {
            slot = i;
            break;
        }
    }
    if (slot < 0) return NULL;

    int fw = (int)fb_width();
    int fh = (int)fb_height();
    int max_h = fh - TASKBAR_H - 4;
    if (w > fw - 8) w = fw - 8;
    if (h > max_h) h = max_h;
    if (x < 0) x = 16;
    if (y < 0) y = 16;
    if (x + w > fw) x = MAX(0, fw - w);
    if (y + h > fh - TASKBAR_H) y = MAX(0, fh - TASKBAR_H - h);

    window_t *win = &g_windows[slot];
    memset(win, 0, sizeof(*win));
    win->id       = g_next_win_id++;
    win->app_type = app;
    strncpy(win->title, title ? title : "Window", sizeof(win->title) - 1);
    win->icon_id  = icon_id;
    win->x = x; win->y = y; win->w = w; win->h = h;
    win->save_x = x; win->save_y = y; win->save_w = w; win->save_h = h;
    win->visible  = true;

    wm_focus_window(win);
    return win;
}

void wm_close_window(window_t *win) {
    int slot = win_slot_of(win);
    if (slot < 0 || !g_windows[slot].visible) return;

    if (win->on_close) win->on_close(win);
    if (win->state) {
        kfree(win->state);
        win->state = NULL;
    }
    zorder_remove(slot);
    memset(win, 0, sizeof(*win));

    /* Focus new top non-minimized window */
    for (int i = g_zcount - 1; i >= 0; i--) {
        window_t *top = &g_windows[g_zorder[i]];
        if (top->visible && !top->minimized) {
            top->focused = true;
            break;
        }
    }
    g_dirty = true;
}

window_t *wm_find_by_app(app_type_t app) {
    for (int i = g_zcount - 1; i >= 0; i--) {
        window_t *w = &g_windows[g_zorder[i]];
        if (w->visible && w->app_type == app) return w;
    }
    return NULL;
}

void wm_open_app(app_type_t app) {
    window_t *existing = wm_find_by_app(app);
    if (existing && app != APP_TERMINAL) {
        wm_focus_window(existing);
        return;
    }
    int fw = (int)fb_width();
    int fh = (int)fb_height();
    int cascade = (g_zcount % 5) * 24;
    switch (app) {
        case APP_TERMINAL: app_terminal_open(120 + cascade, 40 + cascade, MIN(560, fw - 140), MIN(400, fh - 110)); break;
        case APP_FILES:    app_files_open(140 + cascade, 50 + cascade, MIN(560, fw - 160), MIN(400, fh - 120)); break;
        case APP_NOTES:    app_notes_open(180 + cascade, 48 + cascade, MIN(520, fw - 200), MIN(420, fh - 110)); break;
        case APP_CALC:     app_calc_open(240 + cascade, 80 + cascade, 268, 356); break;
        case APP_SYSMON:   app_sysmon_open(130 + cascade, 60 + cascade, MIN(544, fw - 150), MIN(288, fh - 120)); break;
        case APP_PAINT:    app_paint_open(160 + cascade, 50 + cascade, MIN(540, fw - 180), MIN(410, fh - 110)); break;
        case APP_SETTINGS: app_settings_open(170 + cascade, 60 + cascade, MIN(520, fw - 190), MIN(380, fh - 110), 0); break;
        case APP_BROWSER:  app_browser_open(140 + cascade, 34 + cascade, MIN(680, fw - 160), MIN(500, fh - 96)); break;
        default: break;
    }
}

static int icon_stride_y(void) {
    int avail = (int)fb_height() - TASKBAR_H - 24;
    int s = avail / APP_COUNT;
    return CLAMP(s, 62, 86);
}

static rect_t icon_rect(int idx) {
    int stride = icon_stride_y();
    rect_t r = { 16, 14 + idx * stride, 76, stride - 6 };
    return r;
}

static rect_t start_btn_rect(void) {
    rect_t r = { 8, (int)fb_height() - TASKBAR_H + 6, 98, TASKBAR_H - 12 };
    return r;
}

static rect_t start_menu_rect(void) {
    int h = 432;
    int y = (int)fb_height() - TASKBAR_H - h - 8;
    if (y < 6) y = 6;
    rect_t r = { 8, y, 276, MIN(h, (int)fb_height() - TASKBAR_H - 14) };
    return r;
}

static bool pt_in_rect(int px, int py, rect_t r) {
    return px >= r.x && py >= r.y && px < r.x + r.w && py < r.y + r.h;
}

static bool pt_in_box(int px, int py, int x, int y, int w, int h) {
    return px >= x && py >= y && px < x + w && py < y + h;
}

static void draw_desktop_icons(void) {
    for (int i = 0; i < APP_COUNT; i++) {
        rect_t r = icon_rect(i);
        bool hovered = pt_in_rect(g_mx, g_my, r) && !g_start_menu_open;
        if (g_selected_icon == i) {
            gfx_fill_rounded_rect_alpha(r.x, r.y, r.w, r.h, 8, g_palette.accent, 90);
            gfx_draw_rounded_rect(r.x, r.y, r.w, r.h, 8, g_palette.accent);
        } else if (hovered) {
            gfx_fill_rounded_rect_alpha(r.x, r.y, r.w, r.h, 8, 0xFFFFFFFF, 30);
        }

        int isz = (r.h >= 72) ? 38 : 32;
        gfx_draw_app_icon(g_apps[i].icon_id, r.x + (r.w - isz) / 2, r.y + 6, isz);

        const char *lbl = g_apps[i].label;
        int lw = (int)strlen(lbl) * FONT_W;
        int lx = r.x + (r.w - lw) / 2;
        int ly = r.y + isz + 10;
        if (ly + FONT_H <= r.y + r.h + 2) {
            gfx_draw_text_shadow(lx, ly, lbl, 0xFFFFFFFF, 0xFF000000);
        }
    }
}

static void draw_window(window_t *win) {
    if (!win->visible || win->minimized) return;

    int x = win->x, y = win->y, w = win->w, h = win->h;
    int rad = win->maximized ? 0 : 8;

    if (!win->maximized) {
        gfx_draw_shadow(x, y, w, h, rad, 5);
    }

    uint32_t tb_col = win->focused ? g_palette.title_bg : g_palette.title_inactive;
    uint32_t br_col = win->focused ? g_palette.border_focus : g_palette.border;

    /* Window body */
    gfx_fill_rounded_rect(x, y, w, h, rad, g_palette.win_bg);
    /* Titlebar */
    gfx_fill_rounded_rect(x, y, w, TITLEBAR_H, rad, tb_col);
    gfx_fill_rect(x, y + TITLEBAR_H - rad - 1, w, rad + 1, tb_col);
    gfx_fill_rect(x, y + TITLEBAR_H - 1, w, 1, g_palette.border);

    /* App mini icon & title */
    gfx_draw_app_icon(win->icon_id, x + 8, y + 6, 18);
    gfx_draw_text_clipped(x + 32, y + 7, w - 120, win->title,
                          win->focused ? g_palette.text : g_palette.text_dim);

    /* Window control buttons (Minimize, Maximize, Close) */
    int btn_y = y + 7;
    int bx_close = x + w - 24;
    int bx_max   = x + w - 48;
    int bx_min   = x + w - 72;

    bool h_close = pt_in_box(g_mx, g_my, bx_close - 2, btn_y - 2, 20, 20);
    bool h_max   = pt_in_box(g_mx, g_my, bx_max - 2, btn_y - 2, 20, 20);
    bool h_min   = pt_in_box(g_mx, g_my, bx_min - 2, btn_y - 2, 20, 20);

    gfx_fill_circle(bx_min + 8, btn_y + 8, 7, h_min ? 0xFFFBBF24 : 0xFFD97706);
    gfx_fill_circle(bx_max + 8, btn_y + 8, 7, h_max ? 0xFF34D399 : 0xFF059669);
    gfx_fill_circle(bx_close + 8, btn_y + 8, 7, h_close ? 0xFFF87171 : 0xFFDC2626);

    if (h_min) {
        gfx_fill_rect(bx_min + 4, btn_y + 10, 8, 2, 0xFF1E293B);
    }
    if (h_max) {
        gfx_draw_rect(bx_max + 5, btn_y + 5, 6, 6, 0xFF064E3B);
    }
    if (h_close) {
        gfx_draw_line(bx_close + 5, btn_y + 5, bx_close + 11, btn_y + 11, 0xFF450A0A);
        gfx_draw_line(bx_close + 11, btn_y + 5, bx_close + 5, btn_y + 11, 0xFF450A0A);
    }

    /* Client area clipped safely inside window bounds */
    int cx = x + 1;
    int cy = y + TITLEBAR_H;
    int cw = w - 2;
    int ch = h - TITLEBAR_H - 1;
    if (win->on_draw && cw > 0 && ch > 0) {
        gfx_push_clip(cx, cy, cw, ch);
        win->on_draw(win, cx, cy, cw, ch);
        gfx_pop_clip();
    }

    gfx_draw_rounded_rect(x, y, w, h, rad, br_col);
}

static void draw_taskbar(void) {
    int fw = (int)fb_width();
    int fh = (int)fb_height();
    int ty = fh - TASKBAR_H;

    /* Translucent frosted dark taskbar */
    gfx_fill_rect_alpha(0, ty, fw, TASKBAR_H, 0xFF0B1120, 224);
    gfx_fill_rect(0, ty, fw, 1, 0xFF334155);

    /* Start button */
    rect_t sb = start_btn_rect();
    bool sb_hover = pt_in_rect(g_mx, g_my, sb);
    uint32_t sb_col = (g_start_menu_open || sb_hover) ? 0xFF1E3A5F : 0xFF1E293B;
    gfx_fill_rounded_rect(sb.x, sb.y, sb.w, sb.h, 6, sb_col);
    gfx_draw_rounded_rect(sb.x, sb.y, sb.w, sb.h, 6, g_start_menu_open ? g_palette.accent : 0xFF334155);
    gfx_draw_miguel_logo(sb.x + 6, sb.y + 5, 22);
    gfx_draw_text(sb.x + 34, sb.y + 8, "Miguel", 0xFFFFFFFF);

    /* Open window pills */
    int open_count = 0;
    for (int i = 0; i < MAX_WINDOWS; i++) {
        if (g_windows[i].visible) open_count++;
    }
    int px = sb.x + sb.w + 12;
    int tray_w = 304;
    int avail = fw - px - tray_w - 8;
    int pill_w = (open_count > 0) ? MIN(160, avail / open_count - 6) : 120;
    if (pill_w < 54) pill_w = 54;

    for (int i = 0; i < MAX_WINDOWS; i++) {
        window_t *win = &g_windows[i];
        if (!win->visible) continue;
        if (px + pill_w > fw - tray_w) break;

        bool active = win->focused && !win->minimized;
        uint32_t bg = active ? 0xFF1E293B : 0xFF0F172A;
        if (pt_in_box(g_mx, g_my, px, ty + 6, pill_w, TASKBAR_H - 12)) {
            bg = 0xFF334155;
        }
        gfx_fill_rounded_rect(px, ty + 6, pill_w, TASKBAR_H - 12, 6, bg);
        if (active) {
            gfx_fill_rect(px + 10, ty + TASKBAR_H - 9, pill_w - 20, 3, g_palette.accent);
        }
        gfx_draw_app_icon(win->icon_id, px + 6, ty + 13, 18);
        gfx_draw_text_clipped(px + 28, ty + 14, pill_w - 34, win->title,
                              win->minimized ? 0xFF94A3B8 : 0xFFFFFFFF);
        px += pill_w + 6;
    }

    /* System tray: NET pill, mini CPU sparkline, RAM %, RTC clock */
    int tx = fw - tray_w;
    gfx_fill_rect(tx, ty + 9, 1, TASKBAR_H - 18, 0xFF334155);

    /* Network status pill (click opens Browser) */
    const net_state_t *ns = net_get_state();
    int nx = tx + 8;
    int ny = ty + 10;
    gfx_fill_rounded_rect(nx, ny, 48, 24, 4,
                          pt_in_box(g_mx, g_my, nx, ny, 48, 24) ? 0xFF334155 : 0xFF0F172A);
    gfx_draw_rounded_rect(nx, ny, 48, 24, 4, ns->dhcp_ok ? 0xFF10B981 : 0xFF475569);
    gfx_fill_circle(nx + 9, ny + 12, 3, ns->dhcp_ok ? 0xFF34D399 : 0xFFF59E0B);
    gfx_draw_text(nx + 17, ny + 4, ns->dhcp_ok ? "NET" : "OFF", ns->dhcp_ok ? 0xFF6EE7B7 : 0xFFFCD34D);

    /* Mini CPU sparkline */
    uint8_t cpu_h[TELEMETRY_HIST];
    size_t hcnt = 0;
    telemetry_get_history(cpu_h, NULL, &hcnt);
    int gx = tx + 64;
    int gy = ty + 10;
    gfx_fill_rounded_rect(gx, gy, 54, 24, 4, 0xFF0F172A);
    gfx_draw_rounded_rect(gx, gy, 54, 24, 4, 0xFF334155);
    if (hcnt > 0) {
        int show = (int)MIN(hcnt, (size_t)24);
        int start = (int)hcnt - show;
        for (int i = 0; i < show; i++) {
            int v = cpu_h[start + i];
            int bh = CLAMP((v * 20) / 100, 1, 20);
            gfx_fill_rect(gx + 3 + i * 2, gy + 22 - bh, 1, bh, g_palette.accent);
        }
    }

    /* RAM indicator */
    pmm_stats_t pm;
    pmm_get_stats(&pm);
    uint64_t used_mb = pm.used_bytes / (1024ULL * 1024ULL);
    uint64_t tot_mb  = pm.total_bytes / (1024ULL * 1024ULL);
    char ram_str[24];
    snprintf(ram_str, sizeof(ram_str), "%llu/%lluM", (unsigned long long)used_mb, (unsigned long long)tot_mb);
    gfx_draw_text(tx + 126, ty + 6, "RAM", 0xFF94A3B8);
    gfx_draw_text(tx + 126, ty + 22, ram_str, 0xFFE2E8F0);

    /* RTC Clock */
    rtc_time_t now;
    rtc_read(&now);
    char time_str[16], date_str[16];
    snprintf(time_str, sizeof(time_str), "%02u:%02u:%02u", now.hour, now.minute, now.second);
    snprintf(date_str, sizeof(date_str), "%04u-%02u-%02u", now.year, now.month, now.day);
    gfx_draw_text(fw - 88, ty + 6, time_str, 0xFFFFFFFF);
    gfx_draw_text(fw - 96, ty + 22, date_str, 0xFF94A3B8);
}

static void draw_start_menu(void) {
    if (!g_start_menu_open) return;
    rect_t m = start_menu_rect();
    gfx_draw_shadow(m.x, m.y, m.w, m.h, 10, 6);
    gfx_fill_rounded_rect(m.x, m.y, m.w, m.h, 10, 0xFF0E1626);
    gfx_draw_rounded_rect(m.x, m.y, m.w, m.h, 10, g_palette.accent);

    /* Header */
    gfx_draw_miguel_logo(m.x + 14, m.y + 12, 34);
    gfx_draw_text(m.x + 58, m.y + 12, "Miguel OS 1.0", 0xFFFFFFFF);
    gfx_draw_text(m.x + 58, m.y + 30, "Unix-compat + Live Net", 0xFF7DD3FC);
    gfx_fill_rect(m.x + 12, m.y + 54, m.w - 24, 1, 0xFF334155);

    /* App list */
    int iy = m.y + 62;
    for (int i = 0; i < APP_COUNT; i++) {
        rect_t row = { m.x + 10, iy, m.w - 20, 34 };
        if (pt_in_rect(g_mx, g_my, row)) {
            gfx_fill_rounded_rect(row.x, row.y, row.w, row.h, 6, 0xFF1E293B);
        }
        gfx_draw_app_icon(g_apps[i].icon_id, row.x + 8, row.y + 5, 24);
        gfx_draw_text(row.x + 40, row.y + 2, g_apps[i].label, 0xFFFFFFFF);
        gfx_draw_text(row.x + 40, row.y + 17, g_apps[i].desc, 0xFF94A3B8);
        iy += 36;
    }

    int div_y = m.y + m.h - 74;
    gfx_fill_rect(m.x + 12, div_y, m.w - 24, 1, 0xFF334155);

    /* About button */
    rect_t about_r = { m.x + 10, div_y + 6, m.w - 20, 26 };
    if (pt_in_rect(g_mx, g_my, about_r)) {
        gfx_fill_rounded_rect(about_r.x, about_r.y, about_r.w, about_r.h, 6, 0xFF1E293B);
    }
    gfx_draw_app_icon(ICON_INFO, about_r.x + 6, about_r.y + 4, 18);
    gfx_draw_text(about_r.x + 32, about_r.y + 5, "About Miguel OS", 0xFFE2E8F0);

    /* Reboot / Shutdown buttons */
    int bw = (m.w - 28) / 2;
    rect_t reb_r = { m.x + 10, m.y + m.h - 36, bw, 28 };
    rect_t pwr_r = { m.x + 18 + bw, m.y + m.h - 36, bw, 28 };
    gfx_fill_rounded_rect(reb_r.x, reb_r.y, reb_r.w, reb_r.h, 6,
                          pt_in_rect(g_mx, g_my, reb_r) ? 0xFF1D4ED8 : 0xFF1E293B);
    gfx_draw_text(reb_r.x + 28, reb_r.y + 6, "Reboot", 0xFFFFFFFF);
    gfx_draw_app_icon(ICON_REBOOT, reb_r.x + 6, reb_r.y + 5, 18);

    gfx_fill_rounded_rect(pwr_r.x, pwr_r.y, pwr_r.w, pwr_r.h, 6,
                          pt_in_rect(g_mx, g_my, pwr_r) ? 0xFFB91C1C : 0xFF450A0A);
    gfx_draw_text(pwr_r.x + 28, pwr_r.y + 6, "Shutdown", 0xFFFFFFFF);
    gfx_draw_app_icon(ICON_POWER, pwr_r.x + 6, pwr_r.y + 5, 18);
}

static void render_desktop(void) {
    int fw = (int)fb_width();
    int fh = (int)fb_height();
    gfx_reset_clip();

    if (g_wall_buf) {
        fast_memcpy64(fb_backbuffer(), g_wall_buf, (size_t)fw * (size_t)fh * 4);
    } else {
        gfx_fill_gradient_v(0, 0, fw, fh, g_themes[g_theme_idx].wall_top, g_themes[g_theme_idx].wall_bot);
    }

    draw_desktop_icons();

    for (int i = 0; i < g_zcount; i++) {
        draw_window(&g_windows[g_zorder[i]]);
    }

    draw_taskbar();
    draw_start_menu();
    gfx_draw_cursor(g_mx, g_my);
    fb_swap();
    g_dirty = false;
}

static void handle_mouse(const mouse_event_t *ev) {
    g_mx = ev->x;
    g_my = ev->y;
    uint8_t btns = ev->buttons;
    bool left_down = (btns & MOUSE_LEFT) && !(g_prev_btn & MOUSE_LEFT);
    bool left_up   = !(btns & MOUSE_LEFT) && (g_prev_btn & MOUSE_LEFT);
    int fw = (int)fb_width();
    int fh = (int)fb_height();

    g_dirty = true;

    /* Ongoing titlebar drag */
    if (g_drag_win_idx >= 0) {
        if (left_up || !(btns & MOUSE_LEFT)) {
            g_drag_win_idx = -1;
        } else {
            window_t *dw = &g_windows[g_drag_win_idx];
            if (dw->visible && !dw->maximized) {
                dw->x = CLAMP(g_mx - g_drag_off_x, -dw->w + 80, fw - 80);
                dw->y = CLAMP(g_my - g_drag_off_y, 0, fh - TASKBAR_H - TITLEBAR_H);
            }
            g_prev_btn = btns;
            return;
        }
    }

    if (left_down) {
        /* 1. Start Menu interactions */
        if (g_start_menu_open) {
            rect_t m = start_menu_rect();
            if (pt_in_rect(g_mx, g_my, m)) {
                int iy = m.y + 62;
                for (int i = 0; i < APP_COUNT; i++) {
                    rect_t row = { m.x + 10, iy, m.w - 20, 34 };
                    if (pt_in_rect(g_mx, g_my, row)) {
                        g_start_menu_open = false;
                        wm_open_app(g_apps[i].app);
                        g_prev_btn = btns;
                        return;
                    }
                    iy += 36;
                }
                int div_y = m.y + m.h - 74;
                rect_t about_r = { m.x + 10, div_y + 6, m.w - 20, 26 };
                if (pt_in_rect(g_mx, g_my, about_r)) {
                    g_start_menu_open = false;
                    app_settings_open(180, 70, MIN(520, fw - 200), MIN(380, fh - 120), 2);
                    g_prev_btn = btns;
                    return;
                }
                int bw = (m.w - 28) / 2;
                rect_t reb_r = { m.x + 10, m.y + m.h - 36, bw, 28 };
                rect_t pwr_r = { m.x + 18 + bw, m.y + m.h - 36, bw, 28 };
                if (pt_in_rect(g_mx, g_my, reb_r)) {
                    power_reboot();
                } else if (pt_in_rect(g_mx, g_my, pwr_r)) {
                    power_shutdown();
                }
                g_prev_btn = btns;
                return;
            }
            /* Click outside closes menu */
            if (!pt_in_rect(g_mx, g_my, start_btn_rect())) {
                g_start_menu_open = false;
            }
        }

        /* 2. Taskbar interactions */
        int ty = fh - TASKBAR_H;
        if (g_my >= ty) {
            if (pt_in_rect(g_mx, g_my, start_btn_rect())) {
                g_start_menu_open = !g_start_menu_open;
                g_prev_btn = btns;
                return;
            }
            /* NET tray pill click opens Browser */
            int tray_w = 304;
            int tx = fw - tray_w;
            if (pt_in_box(g_mx, g_my, tx + 8, ty + 10, 48, 24)) {
                wm_open_app(APP_BROWSER);
                g_prev_btn = btns;
                return;
            }
            /* Check open window pills */
            int open_count = 0;
            for (int i = 0; i < MAX_WINDOWS; i++) {
                if (g_windows[i].visible) open_count++;
            }
            int px = start_btn_rect().x + start_btn_rect().w + 12;
            int avail = fw - px - tray_w - 8;
            int pill_w = (open_count > 0) ? MIN(160, avail / open_count - 6) : 120;
            if (pill_w < 54) pill_w = 54;
            for (int i = 0; i < MAX_WINDOWS; i++) {
                window_t *win = &g_windows[i];
                if (!win->visible) continue;
                if (pt_in_box(g_mx, g_my, px, ty + 6, pill_w, TASKBAR_H - 12)) {
                    if (win->focused && !win->minimized) {
                        win->minimized = true;
                        win->focused = false;
                    } else {
                        wm_focus_window(win);
                    }
                    g_prev_btn = btns;
                    return;
                }
                px += pill_w + 6;
            }
            g_prev_btn = btns;
            return;
        }

        /* 3. Window hit-testing (front to back) */
        for (int i = g_zcount - 1; i >= 0; i--) {
            int slot = g_zorder[i];
            window_t *win = &g_windows[slot];
            if (!win->visible || win->minimized) continue;
            if (pt_in_box(g_mx, g_my, win->x, win->y, win->w, win->h)) {
                wm_focus_window(win);
                g_selected_icon = -1;

                /* Titlebar buttons / drag */
                if (g_my < win->y + TITLEBAR_H) {
                    int btn_y = win->y + 7;
                    if (pt_in_box(g_mx, g_my, win->x + win->w - 26, btn_y - 2, 20, 20)) {
                        wm_close_window(win);
                    } else if (pt_in_box(g_mx, g_my, win->x + win->w - 50, btn_y - 2, 20, 20)) {
                        if (win->maximized) {
                            win->x = win->save_x; win->y = win->save_y;
                            win->w = win->save_w; win->h = win->save_h;
                            win->maximized = false;
                        } else {
                            win->save_x = win->x; win->save_y = win->y;
                            win->save_w = win->w; win->save_h = win->h;
                            win->x = 0; win->y = 0;
                            win->w = fw; win->h = fh - TASKBAR_H;
                            win->maximized = true;
                        }
                    } else if (pt_in_box(g_mx, g_my, win->x + win->w - 74, btn_y - 2, 20, 20)) {
                        win->minimized = true;
                        win->focused = false;
                    } else if (!win->maximized) {
                        g_drag_win_idx = slot;
                        g_drag_off_x = g_mx - win->x;
                        g_drag_off_y = g_my - win->y;
                    }
                    g_prev_btn = btns;
                    return;
                }

                /* Forward click to client area */
                if (win->on_mouse) {
                    win->on_mouse(win, g_mx - (win->x + 1), g_my - (win->y + TITLEBAR_H), btns, g_prev_btn);
                }
                g_prev_btn = btns;
                return;
            }
        }

        /* 4. Desktop icons */
        g_selected_icon = -1;
        for (int i = 0; i < APP_COUNT; i++) {
            if (pt_in_rect(g_mx, g_my, icon_rect(i))) {
                uint64_t now = pit_get_ticks();
                g_selected_icon = i;
                if (g_last_icon_click == i && (now - g_last_icon_tick) <= 60) {
                    wm_open_app(g_apps[i].app);
                    g_last_icon_click = -1;
                } else {
                    g_last_icon_click = i;
                    g_last_icon_tick = now;
                }
                g_prev_btn = btns;
                return;
            }
        }
    } else if (btns != 0 || g_prev_btn != 0) {
        /* Forward mouse drag / release to focused top window if inside */
        for (int i = g_zcount - 1; i >= 0; i--) {
            window_t *win = &g_windows[g_zorder[i]];
            if (!win->visible || win->minimized) continue;
            if (win->focused && win->on_mouse &&
                pt_in_box(g_mx, g_my, win->x + 1, win->y + TITLEBAR_H, win->w - 2, win->h - TITLEBAR_H - 1)) {
                win->on_mouse(win, g_mx - (win->x + 1), g_my - (win->y + TITLEBAR_H), btns, g_prev_btn);
                break;
            }
        }
    }

    g_prev_btn = btns;
}

static void handle_key(const key_event_t *ev) {
    if (!ev->pressed) return;

    /* Global shortcut: Ctrl+Alt+T opens/focuses Terminal */
    if ((ev->modifiers & MOD_CTRL) && (ev->modifiers & MOD_ALT) &&
        (ev->keycode == 't' || ev->keycode == 'T')) {
        wm_open_app(APP_TERMINAL);
        return;
    }

    /* Global shortcut: Alt+Tab cycles windows */
    if ((ev->modifiers & MOD_ALT) && ev->keycode == KEY_TAB) {
        if (g_zcount >= 2) {
            int bottom = g_zorder[0];
            wm_focus_window(&g_windows[bottom]);
        }
        return;
    }

    /* Global shortcut: Alt+F4 closes focused window */
    if ((ev->modifiers & MOD_ALT) && ev->keycode == KEY_F4) {
        for (int i = g_zcount - 1; i >= 0; i--) {
            window_t *win = &g_windows[g_zorder[i]];
            if (win->visible && win->focused) {
                wm_close_window(win);
                return;
            }
        }
        return;
    }

    /* Escape closes start menu */
    if (ev->keycode == KEY_ESCAPE && g_start_menu_open) {
        g_start_menu_open = false;
        g_dirty = true;
        return;
    }

    /* Forward to focused window */
    for (int i = g_zcount - 1; i >= 0; i--) {
        window_t *win = &g_windows[g_zorder[i]];
        if (win->visible && !win->minimized && win->focused) {
            if (win->on_key) {
                win->on_key(win, ev);
                g_dirty = true;
            }
            return;
        }
    }
}

void desktop_run(void) {
    memset(g_windows, 0, sizeof(g_windows));
    g_zcount = 0;
    rebuild_palette();

    int fw = (int)fb_width();
    int fh = (int)fb_height();
    g_mx = fw / 2;
    g_my = fh / 2;

    size_t wall_bytes = (size_t)fw * (size_t)fh * 4;
    uint64_t wall_phys = pmm_alloc_contiguous(ALIGN_UP(wall_bytes, PAGE_SIZE) / PAGE_SIZE);
    if (wall_phys) {
        g_wall_buf = (uint32_t *)(uintptr_t)wall_phys;
        render_wallpaper_cache();
    }

    /* Open clean non-overlapping default desktop workspace */
    if (fw >= 960 && fh >= 700) {
        window_t *notes = app_notes_open(666, 22, fw - 682, fh - TASKBAR_H - 38);
        UNUSED(notes);
        app_notes_open_file("/home/miguel/welcome.txt");
        app_sysmon_open(108, 432, 544, fh - TASKBAR_H - 448);
        window_t *term = app_terminal_open(108, 22, 544, 396);
        wm_focus_window(term);
    } else {
        app_notes_open(fw - 234, 16, 220, fh - TASKBAR_H - 30);
        app_notes_open_file("/home/miguel/welcome.txt");
        app_sysmon_open(100, fh - TASKBAR_H - 208, fw - 348, 194);
        window_t *term = app_terminal_open(100, 16, fw - 348, fh - TASKBAR_H - 236);
        wm_focus_window(term);
    }

    /* Prime telemetry once before initial draw */
    task_yield();
    task_yield();
    task_yield();

    render_desktop();
    klog("[MDE] Desktop ready (%dx%d, theme=%s)", fw, fh, g_themes[g_theme_idx].name);

    uint64_t last_refresh_tick = pit_get_ticks();
    for (;;) {
        bool had_event = false;
        key_event_t kev;
        while (keyboard_poll_event(&kev)) {
            handle_key(&kev);
            had_event = true;
        }
        mouse_event_t mev;
        while (mouse_poll_event(&mev)) {
            handle_mouse(&mev);
            had_event = true;
        }

        uint64_t now = pit_get_ticks();
        if (now >= last_refresh_tick + 50) {
            last_refresh_tick = now;
            g_dirty = true; /* Refresh RTC clock, cursor blink, and live system monitor */
        }

        net_poll();
        task_yield();

        if (g_dirty) {
            render_desktop();
        } else if (!had_event) {
            hlt();
        }
    }
}
