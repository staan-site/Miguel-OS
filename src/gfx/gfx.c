#include "gfx.h"
#include "fb.h"
#include "font8x16.h"
#include "string.h"

#define CLIP_STACK_MAX 8

static rect_t g_clip_stack[CLIP_STACK_MAX];
static int    g_clip_sp = 0;
static rect_t g_clip;

void gfx_init(void) {
    g_clip_sp = 0;
    gfx_reset_clip();
}

void gfx_reset_clip(void) {
    g_clip.x = 0;
    g_clip.y = 0;
    g_clip.w = (int)fb_width();
    g_clip.h = (int)fb_height();
    g_clip_sp = 0;
}

void gfx_set_clip(int x, int y, int w, int h) {
    int fw = (int)fb_width();
    int fh = (int)fb_height();
    int x0 = MAX(x, 0);
    int y0 = MAX(y, 0);
    int x1 = MIN(x + w, fw);
    int y1 = MIN(y + h, fh);
    g_clip.x = x0;
    g_clip.y = y0;
    g_clip.w = MAX(x1 - x0, 0);
    g_clip.h = MAX(y1 - y0, 0);
}

void gfx_push_clip(int x, int y, int w, int h) {
    if (g_clip_sp < CLIP_STACK_MAX) {
        g_clip_stack[g_clip_sp++] = g_clip;
    }
    int x0 = MAX(x, g_clip.x);
    int y0 = MAX(y, g_clip.y);
    int x1 = MIN(x + w, g_clip.x + g_clip.w);
    int y1 = MIN(y + h, g_clip.y + g_clip.h);
    g_clip.x = x0;
    g_clip.y = y0;
    g_clip.w = MAX(x1 - x0, 0);
    g_clip.h = MAX(y1 - y0, 0);
}

void gfx_pop_clip(void) {
    if (g_clip_sp > 0) {
        g_clip = g_clip_stack[--g_clip_sp];
    } else {
        gfx_reset_clip();
    }
}

rect_t gfx_get_clip(void) {
    return g_clip;
}

int gfx_isqrt(int n) {
    if (n <= 0) return 0;
    int x = n;
    int y = (x + 1) / 2;
    while (y < x) {
        x = y;
        y = (x + n / x) / 2;
    }
    return x;
}

uint32_t gfx_lerp_color(uint32_t c0, uint32_t c1, int t, int max_t) {
    if (max_t <= 0 || t <= 0) return c0;
    if (t >= max_t) return c1;
    int r0 = (int)((c0 >> 16) & 0xFF), r1 = (int)((c1 >> 16) & 0xFF);
    int g0 = (int)((c0 >> 8)  & 0xFF), g1 = (int)((c1 >> 8)  & 0xFF);
    int b0 = (int)(c0 & 0xFF),         b1 = (int)(c1 & 0xFF);
    uint32_t r = (uint32_t)(r0 + ((r1 - r0) * t) / max_t);
    uint32_t g = (uint32_t)(g0 + ((g1 - g0) * t) / max_t);
    uint32_t b = (uint32_t)(b0 + ((b1 - b0) * t) / max_t);
    return 0xFF000000U | (r << 16) | (g << 8) | b;
}

uint32_t gfx_blend_color(uint32_t bg, uint32_t fg, uint8_t alpha) {
    if (alpha == 0) return bg;
    if (alpha == 255) return fg | 0xFF000000U;
    uint32_t inv = 255U - alpha;
    uint32_t r = ((((fg >> 16) & 0xFFU) * alpha) + (((bg >> 16) & 0xFFU) * inv)) / 255U;
    uint32_t g = ((((fg >> 8)  & 0xFFU) * alpha) + (((bg >> 8)  & 0xFFU) * inv)) / 255U;
    uint32_t b = (((fg & 0xFFU) * alpha)         + ((bg & 0xFFU) * inv)) / 255U;
    return 0xFF000000U | (r << 16) | (g << 8) | b;
}

static inline void put_raw(int x, int y, uint32_t color) {
    uint32_t *bb = fb_backbuffer();
    if (!bb) return;
    bb[(size_t)y * fb_width() + (size_t)x] = color;
}

void gfx_put_pixel(int x, int y, uint32_t color) {
    if (x < g_clip.x || y < g_clip.y || x >= g_clip.x + g_clip.w || y >= g_clip.y + g_clip.h) {
        return;
    }
    put_raw(x, y, color);
}

void gfx_blend_pixel(int x, int y, uint32_t color, uint8_t alpha) {
    if (alpha == 0) return;
    if (x < g_clip.x || y < g_clip.y || x >= g_clip.x + g_clip.w || y >= g_clip.y + g_clip.h) {
        return;
    }
    uint32_t *bb = fb_backbuffer();
    if (!bb) return;
    size_t idx = (size_t)y * fb_width() + (size_t)x;
    bb[idx] = gfx_blend_color(bb[idx], color, alpha);
}

void gfx_fill_rect(int x, int y, int w, int h, uint32_t color) {
    if (w <= 0 || h <= 0) return;
    int x0 = MAX(x, g_clip.x);
    int y0 = MAX(y, g_clip.y);
    int x1 = MIN(x + w, g_clip.x + g_clip.w);
    int y1 = MIN(y + h, g_clip.y + g_clip.h);
    if (x1 <= x0 || y1 <= y0) return;

    uint32_t *bb = fb_backbuffer();
    uint32_t fw = fb_width();
    size_t rw = (size_t)(x1 - x0);
    for (int row = y0; row < y1; row++) {
        memset32(bb + (size_t)row * fw + (size_t)x0, color, rw);
    }
}

void gfx_fill_rect_alpha(int x, int y, int w, int h, uint32_t color, uint8_t alpha) {
    if (w <= 0 || h <= 0 || alpha == 0) return;
    if (alpha == 255) { gfx_fill_rect(x, y, w, h, color); return; }
    int x0 = MAX(x, g_clip.x);
    int y0 = MAX(y, g_clip.y);
    int x1 = MIN(x + w, g_clip.x + g_clip.w);
    int y1 = MIN(y + h, g_clip.y + g_clip.h);
    if (x1 <= x0 || y1 <= y0) return;

    uint32_t *bb = fb_backbuffer();
    uint32_t fw = fb_width();
    for (int row = y0; row < y1; row++) {
        uint32_t *dst = bb + (size_t)row * fw + (size_t)x0;
        for (int col = 0; col < x1 - x0; col++) {
            dst[col] = gfx_blend_color(dst[col], color, alpha);
        }
    }
}

void gfx_draw_rect(int x, int y, int w, int h, uint32_t color) {
    if (w <= 0 || h <= 0) return;
    gfx_fill_rect(x, y, w, 1, color);
    gfx_fill_rect(x, y + h - 1, w, 1, color);
    gfx_fill_rect(x, y, 1, h, color);
    gfx_fill_rect(x + w - 1, y, 1, h, color);
}

static int corner_inset(int dy_from_edge, int r) {
    if (r <= 0 || dy_from_edge >= r) return 0;
    int dy = r - 1 - dy_from_edge;
    int r2 = r * r;
    int inset = 0;
    while (inset < r) {
        int dx = r - 1 - inset;
        if (dx * dx + dy * dy <= r2) break;
        inset++;
    }
    return inset;
}

void gfx_fill_rounded_rect(int x, int y, int w, int h, int r, uint32_t color) {
    if (w <= 0 || h <= 0) return;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    if (r <= 0) { gfx_fill_rect(x, y, w, h, color); return; }

    for (int dy = 0; dy < h; dy++) {
        int inset = 0;
        if (dy < r) inset = corner_inset(dy, r);
        else if (dy >= h - r) inset = corner_inset(h - 1 - dy, r);
        gfx_fill_rect(x + inset, y + dy, w - inset * 2, 1, color);
    }
}

void gfx_fill_rounded_rect_alpha(int x, int y, int w, int h, int r, uint32_t color, uint8_t alpha) {
    if (w <= 0 || h <= 0 || alpha == 0) return;
    if (alpha == 255) { gfx_fill_rounded_rect(x, y, w, h, r, color); return; }
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    if (r <= 0) { gfx_fill_rect_alpha(x, y, w, h, color, alpha); return; }

    for (int dy = 0; dy < h; dy++) {
        int inset = 0;
        if (dy < r) inset = corner_inset(dy, r);
        else if (dy >= h - r) inset = corner_inset(h - 1 - dy, r);
        gfx_fill_rect_alpha(x + inset, y + dy, w - inset * 2, 1, color, alpha);
    }
}

void gfx_draw_rounded_rect(int x, int y, int w, int h, int r, uint32_t color) {
    if (w <= 0 || h <= 0) return;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    if (r <= 0) { gfx_draw_rect(x, y, w, h, color); return; }

    int prev_inset = -1;
    for (int dy = 0; dy < h; dy++) {
        int inset = 0;
        if (dy < r) inset = corner_inset(dy, r);
        else if (dy >= h - r) inset = corner_inset(h - 1 - dy, r);

        if (dy == 0 || dy == h - 1) {
            gfx_fill_rect(x + inset, y + dy, w - inset * 2, 1, color);
        } else {
            int span = 1;
            if (prev_inset >= 0 && prev_inset != inset) {
                span = MAX(1, (inset > prev_inset ? inset - prev_inset : prev_inset - inset));
            }
            int lx = (prev_inset > inset) ? (x + inset) : (x + inset);
            if (inset > prev_inset && dy > h / 2) {
                lx = x + prev_inset;
                gfx_fill_rect(lx, y + dy, span, 1, color);
                gfx_fill_rect(x + w - prev_inset - span, y + dy, span, 1, color);
            } else if (prev_inset > inset && dy < h / 2) {
                gfx_fill_rect(x + inset, y + dy, span, 1, color);
                gfx_fill_rect(x + w - inset - span, y + dy, span, 1, color);
            } else {
                gfx_put_pixel(x + inset, y + dy, color);
                gfx_put_pixel(x + w - 1 - inset, y + dy, color);
            }
        }
        prev_inset = inset;
    }
}

void gfx_fill_gradient_v(int x, int y, int w, int h, uint32_t c_top, uint32_t c_bot) {
    if (w <= 0 || h <= 0) return;
    int max_t = (h > 1) ? (h - 1) : 1;
    for (int dy = 0; dy < h; dy++) {
        uint32_t c = gfx_lerp_color(c_top, c_bot, dy, max_t);
        gfx_fill_rect(x, y + dy, w, 1, c);
    }
}

void gfx_draw_shadow(int x, int y, int w, int h, int radius, int spread) {
    for (int i = spread; i >= 1; i--) {
        uint8_t alpha = (uint8_t)((spread - i + 1) * 18 / spread + 8);
        gfx_fill_rounded_rect_alpha(x - i + 2, y - i + 4, w + i * 2, h + i * 2,
                                    radius + i, 0xFF000000, alpha);
    }
}

void gfx_draw_line(int x0, int y0, int x1, int y1, uint32_t color) {
    int dx = (x1 >= x0) ? (x1 - x0) : (x0 - x1);
    int sx = (x0 < x1) ? 1 : -1;
    int dy = -((y1 >= y0) ? (y1 - y0) : (y0 - y1));
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx + dy;

    for (;;) {
        gfx_put_pixel(x0, y0, color);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

void gfx_fill_circle(int cx, int cy, int r, uint32_t color) {
    if (r <= 0) { gfx_put_pixel(cx, cy, color); return; }
    int r2 = r * r;
    for (int dy = -r; dy <= r; dy++) {
        int rem = r2 - dy * dy;
        if (rem < 0) continue;
        int span = gfx_isqrt(rem);
        gfx_fill_rect(cx - span, cy + dy, span * 2 + 1, 1, color);
    }
}

void gfx_fill_circle_alpha(int cx, int cy, int r, uint32_t color, uint8_t alpha) {
    if (r <= 0 || alpha == 0) return;
    int r2 = r * r;
    for (int dy = -r; dy <= r; dy++) {
        int rem = r2 - dy * dy;
        if (rem < 0) continue;
        int span = gfx_isqrt(rem);
        gfx_fill_rect_alpha(cx - span, cy + dy, span * 2 + 1, 1, color, alpha);
    }
}

void gfx_draw_circle(int cx, int cy, int r, uint32_t color) {
    if (r <= 0) { gfx_put_pixel(cx, cy, color); return; }
    int x = r;
    int y = 0;
    int err = 1 - r;
    while (x >= y) {
        gfx_put_pixel(cx + x, cy + y, color);
        gfx_put_pixel(cx + y, cy + x, color);
        gfx_put_pixel(cx - y, cy + x, color);
        gfx_put_pixel(cx - x, cy + y, color);
        gfx_put_pixel(cx - x, cy - y, color);
        gfx_put_pixel(cx - y, cy - x, color);
        gfx_put_pixel(cx + y, cy - x, color);
        gfx_put_pixel(cx + x, cy - y, color);
        y++;
        if (err < 0) {
            err += 2 * y + 1;
        } else {
            x--;
            err += 2 * (y - x + 1);
        }
    }
}

void gfx_draw_char(int x, int y, char ch, uint32_t color) {
    uint8_t c = (uint8_t)ch;
    if (c < 0x20 || c > 0x7E) c = '?';
    const uint8_t *glyph = font8x16_data[c - 0x20];
    for (int row = 0; row < FONT_H; row++) {
        uint8_t bits = glyph[row];
        if (!bits) continue;
        int py = y + row;
        if (py < g_clip.y || py >= g_clip.y + g_clip.h) continue;
        for (int col = 0; col < FONT_W; col++) {
            if (bits & (0x80U >> col)) {
                int px = x + col;
                if (px >= g_clip.x && px < g_clip.x + g_clip.w) {
                    put_raw(px, py, color);
                }
            }
        }
    }
}

void gfx_draw_text(int x, int y, const char *str, uint32_t color) {
    if (!str) return;
    int cx = x;
    while (*str) {
        if (*str == '\n') {
            cx = x;
            y += FONT_H;
        } else {
            gfx_draw_char(cx, y, *str, color);
            cx += FONT_W;
        }
        str++;
    }
}

void gfx_draw_text_shadow(int x, int y, const char *str, uint32_t fg, uint32_t shadow) {
    gfx_draw_text(x + 1, y + 1, str, shadow);
    gfx_draw_text(x, y, str, fg);
}

void gfx_draw_text_clipped(int x, int y, int max_w, const char *str, uint32_t color) {
    if (!str || max_w <= 0) return;
    int max_chars = max_w / FONT_W;
    if (max_chars <= 0) return;
    int len = (int)strlen(str);
    if (len <= max_chars) {
        gfx_draw_text(x, y, str, color);
        return;
    }
    for (int i = 0; i < max_chars - 2; i++) {
        gfx_draw_char(x + i * FONT_W, y, str[i], color);
    }
    if (max_chars >= 2) {
        gfx_draw_char(x + (max_chars - 2) * FONT_W, y, '.', color);
        gfx_draw_char(x + (max_chars - 1) * FONT_W, y, '.', color);
    }
}

void gfx_draw_miguel_logo(int x, int y, int size) {
    int r = MAX(4, size / 4);
    /* Rounded vibrant blue-cyan badge */
    gfx_fill_rounded_rect(x, y, size, size, r, 0xFF0EA5E9);
    gfx_fill_rounded_rect_alpha(x, y + size / 2, size, size / 2, r, 0xFF1D4ED8, 120);
    gfx_draw_rounded_rect(x, y, size, size, r, 0xFF7DD3FC);

    /* Crisp geometric 'M' emblem */
    int pad = MAX(3, size / 5);
    int stroke = MAX(2, size / 7);
    int inner_w = size - pad * 2;
    int inner_h = size - pad * 2;
    int lx = x + pad;
    int rx = x + size - pad - stroke;
    int ty = y + pad;
    int by = y + size - pad;
    int mx = x + size / 2;

    gfx_fill_rect(lx, ty, stroke, inner_h, 0xFFFFFFFF);
    gfx_fill_rect(rx, ty, stroke, inner_h, 0xFFFFFFFF);

    /* Diagonal arms of M */
    int steps = MAX(1, inner_h * 2 / 3);
    for (int i = 0; i <= steps; i++) {
        int px1 = lx + (i * (mx - lx - stroke / 2)) / steps;
        int px2 = rx - (i * (rx - mx + stroke / 2)) / steps;
        int py  = ty + (i * (inner_h * 5 / 8)) / steps;
        gfx_fill_rect(px1, py, stroke, MAX(2, stroke * 3 / 4), 0xFFFFFFFF);
        gfx_fill_rect(px2, py, stroke, MAX(2, stroke * 3 / 4), 0xFFFFFFFF);
    }
    UNUSED(inner_w);
    UNUSED(by);
}

void gfx_draw_app_icon(int icon_id, int x, int y, int size) {
    int r = MAX(3, size / 5);
    switch (icon_id) {
        case ICON_MIGUEL:
            gfx_draw_miguel_logo(x, y, size);
            break;
        case ICON_TERMINAL: {
            gfx_fill_rounded_rect(x, y, size, size, r, 0xFF0F172A);
            gfx_draw_rounded_rect(x, y, size, size, r, 0xFF38BDF8);
            int m = MAX(3, size / 4);
            int thick = MAX(1, size / 14);
            for (int t = 0; t < thick; t++) {
                gfx_draw_line(x + m, y + m + t, x + size / 2 - 1, y + size / 2 + t, 0xFF34D399);
                gfx_draw_line(x + m, y + size - m - t, x + size / 2 - 1, y + size / 2 - t, 0xFF34D399);
            }
            gfx_fill_rect(x + size / 2 + 1, y + size - m - thick, MAX(4, size / 4), MAX(2, thick + 1), 0xFF38BDF8);
            break;
        }
        case ICON_FILES:
        case ICON_FOLDER: {
            int tab_h = MAX(3, size / 5);
            gfx_fill_rounded_rect(x + 1, y + tab_h / 2, size * 2 / 5, tab_h + 2, 2, 0xFFF59E0B);
            gfx_fill_rounded_rect(x + 1, y + tab_h + 1, size - 2, size - tab_h - 3, r, 0xFFFBBF24);
            gfx_fill_rect(x + 2, y + tab_h + 3, size - 4, 2, 0xFFFDE68A);
            gfx_draw_rounded_rect(x + 1, y + tab_h + 1, size - 2, size - tab_h - 3, r, 0xFFD97706);
            break;
        }
        case ICON_NOTES:
        case ICON_FILE: {
            int m = MAX(2, size / 8);
            gfx_fill_rounded_rect(x + m, y + 1, size - m * 2, size - 2, 3, 0xFFF8FAFC);
            gfx_draw_rounded_rect(x + m, y + 1, size - m * 2, size - 2, 3, 0xFF94A3B8);
            gfx_fill_rect(x + m + 1, y + 2, size - m * 2 - 2, MAX(3, size / 6), 0xFF3B82F6);
            int ly = y + size / 3;
            int step = MAX(3, size / 6);
            for (int i = 0; i < 3 && ly + i * step < y + size - 4; i++) {
                int lw = (i == 2) ? (size / 3) : (size - m * 2 - 6);
                gfx_fill_rect(x + m + 3, ly + i * step, MAX(3, lw), 2, 0xFF64748B);
            }
            break;
        }
        case ICON_CALC: {
            int m = MAX(1, size / 10);
            gfx_fill_rounded_rect(x + m, y, size - m * 2, size, r, 0xFF334155);
            gfx_draw_rounded_rect(x + m, y, size - m * 2, size, r, 0xFF64748B);
            gfx_fill_rect(x + m + 3, y + 3, size - m * 2 - 6, MAX(4, size / 4), 0xFF67E8F9);
            int bw = MAX(2, (size - m * 2 - 10) / 3);
            int bh = MAX(2, (size - size / 3 - 8) / 3);
            for (int row = 0; row < 3; row++) {
                for (int col = 0; col < 3; col++) {
                    uint32_t bc = (col == 2) ? 0xFFF97316 : 0xFFCBD5E1;
                    gfx_fill_rect(x + m + 3 + col * (bw + 2),
                                  y + size / 3 + 3 + row * (bh + 2), bw, bh, bc);
                }
            }
            break;
        }
        case ICON_SYSMON: {
            gfx_fill_rounded_rect(x, y, size, size, r, 0xFF064E3B);
            gfx_draw_rounded_rect(x, y, size, size, r, 0xFF34D399);
            int mid = y + size / 2 + 1;
            int p = MAX(2, size / 8);
            gfx_draw_line(x + p, mid, x + size / 3, mid, 0xFF6EE7B7);
            gfx_draw_line(x + size / 3, mid, x + size / 2 - 2, y + p + 2, 0xFF34D399);
            gfx_draw_line(x + size / 2 - 2, y + p + 2, x + size / 2 + 2, y + size - p - 2, 0xFF34D399);
            gfx_draw_line(x + size / 2 + 2, y + size - p - 2, x + size * 2 / 3, mid, 0xFF6EE7B7);
            gfx_draw_line(x + size * 2 / 3, mid, x + size - p, mid, 0xFF6EE7B7);
            break;
        }
        case ICON_PAINT: {
            gfx_fill_rounded_rect(x, y, size, size, r, 0xFF312E81);
            gfx_draw_rounded_rect(x, y, size, size, r, 0xFFA78BFA);
            int cr = MAX(2, size / 7);
            gfx_fill_circle(x + size / 3, y + size / 3, cr, 0xFFEF4444);
            gfx_fill_circle(x + size * 2 / 3, y + size / 3, cr, 0xFFFACC15);
            gfx_fill_circle(x + size / 3, y + size * 2 / 3, cr, 0xFF22C55E);
            gfx_fill_circle(x + size * 2 / 3, y + size * 2 / 3, cr, 0xFF38BDF8);
            break;
        }
        case ICON_SETTINGS: {
            gfx_fill_rounded_rect(x, y, size, size, r, 0xFF334155);
            gfx_draw_rounded_rect(x, y, size, size, r, 0xFF94A3B8);
            int cx = x + size / 2;
            int cy = y + size / 2;
            int gr = MAX(3, size / 3);
            gfx_fill_circle(cx, cy, gr, 0xFFE2E8F0);
            gfx_fill_rect(cx - 2, cy - gr - 2, 4, gr * 2 + 4, 0xFFE2E8F0);
            gfx_fill_rect(cx - gr - 2, cy - 2, gr * 2 + 4, 4, 0xFFE2E8F0);
            gfx_fill_circle(cx, cy, MAX(2, gr / 2), 0xFF334155);
            break;
        }
        case ICON_REBOOT:
            gfx_fill_rounded_rect(x, y, size, size, r, 0xFF1E3A8A);
            gfx_draw_circle(x + size / 2, y + size / 2, MAX(3, size / 3), 0xFF93C5FD);
            gfx_fill_rect(x + size / 2, y + 3, size / 3, 2, 0xFFFFFFFF);
            break;
        case ICON_POWER:
            gfx_fill_rounded_rect(x, y, size, size, r, 0xFF7F1D1D);
            gfx_draw_circle(x + size / 2, y + size / 2 + 1, MAX(3, size / 3), 0xFFFCA5A5);
            gfx_fill_rect(x + size / 2 - 1, y + 3, 2, size / 2, 0xFFFFFFFF);
            break;
        case ICON_BROWSER: {
            gfx_fill_rounded_rect(x, y, size, size, r, 0xFF0C4A6E);
            gfx_draw_rounded_rect(x, y, size, size, r, 0xFF38BDF8);
            int cx = x + size / 2;
            int cy = y + size / 2;
            int gr = MAX(4, size * 3 / 8);
            gfx_fill_circle(cx, cy, gr, 0xFF0284C7);
            gfx_draw_circle(cx, cy, gr, 0xFFBAE6FD);
            gfx_draw_line(cx - gr, cy, cx + gr, cy, 0xFFE0F2FE);
            gfx_draw_line(cx, cy - gr, cx, cy + gr, 0xFFE0F2FE);
            gfx_draw_line(cx - gr * 3 / 4, cy - gr / 2, cx + gr * 3 / 4, cy - gr / 2, 0xFF7DD3FC);
            gfx_draw_line(cx - gr * 3 / 4, cy + gr / 2, cx + gr * 3 / 4, cy + gr / 2, 0xFF7DD3FC);
            break;
        }
        case ICON_INFO:
        default:
            gfx_fill_rounded_rect(x, y, size, size, r, 0xFF0284C7);
            gfx_fill_circle(x + size / 2, y + size / 3, MAX(1, size / 10), 0xFFFFFFFF);
            gfx_fill_rect(x + size / 2 - 1, y + size / 2, 2, size / 3, 0xFFFFFFFF);
            break;
    }
}

void gfx_draw_cursor(int x, int y) {
    /* 12x18 crisp arrow cursor: 0=transparent, 1=outline, 2=white fill, 3=shadow */
    static const char *const shape[18] = {
        "1...........",
        "11..........",
        "121.........",
        "1221........",
        "12221.......",
        "122221......",
        "1222221.....",
        "12222221....",
        "122222221...",
        "1222222221..",
        "12222211111.",
        "1221221.....",
        "121.1221....",
        "11..1221....",
        "1....1221...",
        ".....1221...",
        "......11....",
        "............"
    };

    for (int row = 0; row < 18; row++) {
        for (int col = 0; col < 12; col++) {
            char p = shape[row][col];
            if (p == '1' || p == '2') {
                gfx_blend_pixel(x + col + 2, y + row + 2, 0xFF000000, 90);
            }
        }
    }
    for (int row = 0; row < 18; row++) {
        for (int col = 0; col < 12; col++) {
            char p = shape[row][col];
            if (p == '1') gfx_put_pixel(x + col, y + row, 0xFF0F172A);
            else if (p == '2') gfx_put_pixel(x + col, y + row, 0xFFFFFFFF);
        }
    }
}
