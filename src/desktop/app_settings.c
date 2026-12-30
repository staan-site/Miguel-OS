#include "desktop.h"
#include "gfx.h"
#include "font8x16.h"
#include "cpuid.h"
#include "pmm.h"
#include "heap.h"
#include "fb.h"
#include "pci.h"
#include "vfs.h"
#include "net.h"
#include "string.h"

extern const char *kernel_get_bootloader(void);

typedef struct {
    int tab; /* 0=Appearance, 1=Hardware, 2=About */
} settings_state_t;

static void settings_draw(window_t *win, int cx, int cy, int cw, int ch) {
    settings_state_t *st = (settings_state_t *)win->state;
    const mde_palette_t *pal = desktop_palette();
    gfx_fill_rect(cx, cy, cw, ch, pal->win_bg);

    /* Tab bar */
    static const char *const tabs[3] = { "Appearance", "Hardware", "About" };
    int tb_h = 36;
    gfx_fill_rect(cx, cy, cw, tb_h, pal->surface_alt);
    gfx_fill_rect(cx, cy + tb_h - 1, cw, 1, pal->border);
    int tx = cx + 10;
    for (int i = 0; i < 3; i++) {
        int tw = 104;
        bool act = (st->tab == i);
        gfx_fill_rounded_rect(tx, cy + 6, tw, 24, 5, act ? pal->accent : pal->surface);
        int lw = (int)strlen(tabs[i]) * FONT_W;
        gfx_draw_text(tx + (tw - lw) / 2, cy + 10, tabs[i], act ? 0xFFFFFFFF : pal->text);
        tx += tw + 8;
    }

    int py = cy + tb_h + 14;
    if (st->tab == 0) {
        gfx_draw_text(cx + 16, py, "Desktop Theme & Wallpaper", pal->accent);
        py += 26;
        int card_w = (cw - 48) / 2;
        int card_h = 62;
        for (int i = 0; i < desktop_theme_count(); i++) {
            const mde_theme_t *t = desktop_get_theme(i);
            int col = i % 2, row = i / 2;
            int kx = cx + 16 + col * (card_w + 16);
            int ky = py + row * (card_h + 12);
            bool sel = (desktop_theme_index() == i);

            gfx_fill_rounded_rect(kx, ky, card_w, card_h, 8, pal->surface);
            gfx_fill_gradient_v(kx + 8, ky + 10, 44, card_h - 20, t->wall_top, t->wall_bot);
            gfx_fill_rect(kx + 8, ky + card_h - 16, 44, 6, t->accent);
            gfx_draw_text_clipped(kx + 62, ky + 14, card_w - 70, t->name, pal->text);
            gfx_draw_text(kx + 62, ky + 34, sel ? "Active" : "Click to apply",
                          sel ? t->accent : pal->text_dim);
            gfx_draw_rounded_rect(kx, ky, card_w, card_h, 8, sel ? t->accent : pal->border);
        }

        py += (card_h + 12) * 2 + 12;
        gfx_draw_text(cx + 16, py, "Window Chrome Style", pal->accent);
        py += 24;
        bool dark = desktop_is_dark();
        gfx_fill_rounded_rect(cx + 16, py, 130, 30, 6, dark ? pal->accent : pal->surface);
        gfx_draw_rounded_rect(cx + 16, py, 130, 30, 6, pal->border);
        gfx_draw_text(cx + 42, py + 7, "Dark Mode", dark ? 0xFFFFFFFF : pal->text);

        gfx_fill_rounded_rect(cx + 160, py, 130, 30, 6, !dark ? pal->accent : pal->surface);
        gfx_draw_rounded_rect(cx + 160, py, 130, 30, 6, pal->border);
        gfx_draw_text(cx + 182, py + 7, "Light Mode", !dark ? 0xFFFFFFFF : pal->text);
    } else if (st->tab == 1) {
        const cpu_info_t *cpu = cpuid_get_info();
        pmm_stats_t pm;
        heap_stats_t hp;
        pmm_get_stats(&pm);
        heap_get_stats(&hp);
        const fb_info_t *fbi = fb_get_info();
        char line[112];

        gfx_draw_text(cx + 16, py, "System Hardware", pal->accent); py += 22;
        snprintf(line, sizeof(line), "CPU      : %s", cpu->brand);
        gfx_draw_text_clipped(cx + 16, py, cw - 32, line, pal->text); py += 18;
        snprintf(line, sizeof(line), "Features : %s%s%s%s%s%s",
                 cpu->has_fpu ? "FPU " : "", cpu->has_pae ? "PAE " : "",
                 cpu->has_apic ? "APIC " : "", cpu->has_sse ? "SSE " : "",
                 cpu->has_sse2 ? "SSE2 " : "", cpu->has_avx ? "AVX" : "");
        gfx_draw_text_clipped(cx + 16, py, cw - 32, line, pal->text_dim); py += 18;
        snprintf(line, sizeof(line), "Memory   : %llu MiB detected / %llu MiB usable / %llu MiB free",
                 (unsigned long long)(pm.detected_bytes / (1024ULL * 1024ULL)),
                 (unsigned long long)(pm.total_bytes / (1024ULL * 1024ULL)),
                 (unsigned long long)(pm.free_bytes / (1024ULL * 1024ULL)));
        gfx_draw_text_clipped(cx + 16, py, cw - 32, line, pal->text); py += 18;
        snprintf(line, sizeof(line), "Display  : %ux%u %ubpp (pitch %u, fast=%s)",
                 fbi->width, fbi->height, (unsigned)fbi->bpp, fbi->pitch, fbi->fast_xrgb ? "yes" : "no");
        gfx_draw_text_clipped(cx + 16, py, cw - 32, line, pal->text); py += 18;
        snprintf(line, sizeof(line), "Bootload : %s", kernel_get_bootloader());
        gfx_draw_text_clipped(cx + 16, py, cw - 32, line, pal->text); py += 20;

        const net_state_t *ns = net_get_state();
        char sip[20], sgw[20], sdns[20];
        net_ip_to_str(ns->ip, sip, sizeof(sip));
        net_ip_to_str(ns->gateway, sgw, sizeof(sgw));
        net_ip_to_str(ns->dns, sdns, sizeof(sdns));
        gfx_draw_text(cx + 16, py, "Network Interface", pal->accent); py += 18;
        snprintf(line, sizeof(line), "%s | %s | IP %s | GW %s | DNS %s",
                 ns->ready ? ns->nic_name : "none",
                 ns->dhcp_ok ? "ONLINE" : "OFFLINE", sip, sgw, sdns);
        gfx_draw_text_clipped(cx + 16, py, cw - 32, line, pal->text_dim); py += 16;
        snprintf(line, sizeof(line), "MAC %02x:%02x:%02x:%02x:%02x:%02x | RX %llu pkt | TX %llu pkt",
                 ns->mac[0], ns->mac[1], ns->mac[2], ns->mac[3], ns->mac[4], ns->mac[5],
                 (unsigned long long)ns->rx_packets, (unsigned long long)ns->tx_packets);
        gfx_draw_text_clipped(cx + 16, py, cw - 32, line, pal->text_dim); py += 20;

        gfx_draw_text(cx + 16, py, "PCI Bus 0 Devices", pal->accent); py += 18;
        size_t cnt = pci_get_device_count();
        for (size_t i = 0; i < cnt && py + 16 < cy + ch - 8; i++) {
            const pci_device_t *d = pci_get_device(i);
            snprintf(line, sizeof(line), "%02x:%02x.%x  %04x:%04x  %-12s %s",
                     d->bus, d->slot, d->func, d->vendor_id, d->device_id,
                     pci_vendor_name(d->vendor_id),
                     pci_class_name(d->class_code, d->subclass));
            gfx_draw_text_clipped(cx + 16, py, cw - 32, line, pal->text_dim);
            py += 16;
        }
    } else {
        gfx_draw_miguel_logo(cx + cw / 2 - 32, py + 4, 64);
        py += 82;
        const char *t1 = "Miguel OS 1.0.0 (x86_64)";
        const char *t2 = "Custom MiguelKernel + Miguel Desktop Environment";
        const char *t3 = "Written in freestanding C11 & x86_64 Assembly";
        const char *t4 = "Open Source - Licensed under Apache License 2.0";
        gfx_draw_text(cx + (cw - (int)strlen(t1) * FONT_W) / 2, py, t1, pal->text); py += 24;
        gfx_draw_text(cx + (cw - (int)strlen(t2) * FONT_W) / 2, py, t2, pal->accent); py += 20;
        gfx_draw_text(cx + (cw - (int)strlen(t3) * FONT_W) / 2, py, t3, pal->text_dim); py += 26;
        gfx_draw_text(cx + (cw - (int)strlen(t4) * FONT_W) / 2, py, t4, 0xFF34D399); py += 28;

        size_t nodes = 0, bytes = 0;
        vfs_get_stats(&nodes, &bytes);
        char line[96];
        snprintf(line, sizeof(line), "Bootloader: %s  |  VFS: %u nodes (%u B)",
                 kernel_get_bootloader(), (unsigned)nodes, (unsigned)bytes);
        gfx_draw_text_clipped(cx + 24, py, cw - 48, line, pal->text_dim);
    }
}

static void settings_mouse(window_t *win, int lx, int ly, uint8_t btns, uint8_t prev) {
    settings_state_t *st = (settings_state_t *)win->state;
    if (!((btns & MOUSE_LEFT) && !(prev & MOUSE_LEFT))) return;

    int cw = win->w - 2;
    if (ly < 36) {
        int tx = 10;
        for (int i = 0; i < 3; i++) {
            if (lx >= tx && lx < tx + 104 && ly >= 6 && ly < 30) {
                st->tab = i;
                return;
            }
            tx += 112;
        }
        return;
    }

    if (st->tab == 0) {
        int py = 36 + 14 + 26;
        int card_w = (cw - 48) / 2;
        int card_h = 62;
        for (int i = 0; i < desktop_theme_count(); i++) {
            int col = i % 2, row = i / 2;
            int kx = 16 + col * (card_w + 16);
            int ky = py + row * (card_h + 12);
            if (lx >= kx && lx < kx + card_w && ly >= ky && ly < ky + card_h) {
                desktop_set_theme(i);
                return;
            }
        }
        py += (card_h + 12) * 2 + 12 + 24;
        if (ly >= py && ly < py + 30) {
            if (lx >= 16 && lx < 146) desktop_set_dark(true);
            else if (lx >= 160 && lx < 290) desktop_set_dark(false);
        }
    }
}

window_t *app_settings_open(int x, int y, int w, int h, int initial_tab) {
    window_t *existing = wm_find_by_app(APP_SETTINGS);
    if (existing) {
        settings_state_t *st = (settings_state_t *)existing->state;
        if (st && initial_tab >= 0 && initial_tab <= 2) st->tab = initial_tab;
        wm_focus_window(existing);
        return existing;
    }

    settings_state_t *st = (settings_state_t *)kcalloc(1, sizeof(settings_state_t));
    if (!st) return NULL;
    st->tab = CLAMP(initial_tab, 0, 2);

    window_t *win = wm_create_window(APP_SETTINGS, "Settings", ICON_SETTINGS, x, y, w, h);
    if (!win) { kfree(st); return NULL; }
    win->state    = st;
    win->on_draw  = settings_draw;
    win->on_mouse = settings_mouse;
    return win;
}
