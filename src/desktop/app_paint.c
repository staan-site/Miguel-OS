#include "desktop.h"
#include "gfx.h"
#include "fb.h"
#include "font8x16.h"
#include "heap.h"
#include "string.h"

#define CANVAS_W 480
#define CANVAS_H 300

static const uint32_t k_swatches[12] = {
    0xFF0F172A, 0xFFFFFFFF, 0xFFEF4444, 0xFFF97316,
    0xFFFACC15, 0xFF22C55E, 0xFF06B6D4, 0xFF3B82F6,
    0xFF6366F1, 0xFFA855F7, 0xFFEC4899, 0xFF78350F
};

typedef struct {
    uint32_t *canvas;
    uint32_t  color;
    int       brush_size;
    bool      eraser;
    bool      has_prev;
    int       prev_x;
    int       prev_y;
} paint_state_t;

static void paint_dot(paint_state_t *st, int px, int py, uint32_t col) {
    int r = st->brush_size;
    int r2 = r * r;
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            if (dx * dx + dy * dy > r2) continue;
            int x = px + dx, y = py + dy;
            if (x >= 0 && y >= 0 && x < CANVAS_W && y < CANVAS_H) {
                st->canvas[(size_t)y * CANVAS_W + (size_t)x] = col;
            }
        }
    }
}

static void paint_stroke(paint_state_t *st, int x0, int y0, int x1, int y1) {
    uint32_t col = st->eraser ? 0xFFFFFFFF : st->color;
    int dx = (x1 >= x0) ? (x1 - x0) : (x0 - x1);
    int sx = (x0 < x1) ? 1 : -1;
    int dy = -((y1 >= y0) ? (y1 - y0) : (y0 - y1));
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        paint_dot(st, x0, y0, col);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void paint_draw(window_t *win, int cx, int cy, int cw, int ch) {
    paint_state_t *st = (paint_state_t *)win->state;
    const mde_palette_t *pal = desktop_palette();
    gfx_fill_rect(cx, cy, cw, ch, pal->win_bg);

    /* Toolbar */
    int tb_h = 44;
    gfx_fill_rect(cx, cy, cw, tb_h, pal->surface_alt);
    gfx_fill_rect(cx, cy + tb_h - 1, cw, 1, pal->border);

    /* Color swatches */
    for (int i = 0; i < 12; i++) {
        int sx = cx + 8 + i * 22;
        int sy = cy + 12;
        gfx_fill_rounded_rect(sx, sy, 18, 20, 4, k_swatches[i]);
        uint32_t bcol = (!st->eraser && st->color == k_swatches[i]) ? pal->accent : 0xFF475569;
        gfx_draw_rounded_rect(sx, sy, 18, 20, 4, bcol);
    }

    /* Brush sizes S/M/L */
    static const int sizes[3] = { 2, 5, 9 };
    for (int i = 0; i < 3; i++) {
        int bx = cx + 282 + i * 28;
        int by = cy + 10;
        bool sel = (st->brush_size == sizes[i]);
        gfx_fill_rounded_rect(bx, by, 24, 24, 5, sel ? pal->accent : pal->surface);
        gfx_fill_circle(bx + 12, by + 12, sizes[i] - 1 > 7 ? 7 : sizes[i],
                        sel ? 0xFFFFFFFF : pal->text);
    }

    /* Eraser & Clear */
    int ex = cx + 372, clx = cx + 436;
    gfx_fill_rounded_rect(ex, cy + 10, 58, 24, 5, st->eraser ? pal->accent : pal->surface);
    gfx_draw_text(ex + 5, cy + 14, "Erase", st->eraser ? 0xFFFFFFFF : pal->text);
    gfx_fill_rounded_rect(clx, cy + 10, 56, 24, 5, 0xFFDC2626);
    gfx_draw_text(clx + 8, cy + 14, "Clear", 0xFFFFFFFF);

    /* Canvas */
    int ox = cx + (cw - CANVAS_W) / 2;
    int oy = cy + tb_h + (ch - tb_h - CANVAS_H) / 2;
    if (ox < cx + 4) ox = cx + 4;
    if (oy < cy + tb_h + 4) oy = cy + tb_h + 4;

    gfx_draw_rect(ox - 1, oy - 1, CANVAS_W + 2, CANVAS_H + 2, pal->border);
    int copy_w = MIN(CANVAS_W, cw - 8);
    int copy_h = MIN(CANVAS_H, ch - tb_h - 8);
    if (copy_w > 0 && copy_h > 0) {
        uint32_t *bb = fb_backbuffer();
        uint32_t fw = fb_width();
        rect_t clip = gfx_get_clip();
        for (int row = 0; row < copy_h; row++) {
            int dy = oy + row;
            if (dy < clip.y || dy >= clip.y + clip.h) continue;
            int sx0 = MAX(0, clip.x - ox);
            int sx1 = MIN(copy_w, clip.x + clip.w - ox);
            if (sx1 <= sx0) continue;
            fast_memcpy64(bb + (size_t)dy * fw + (size_t)(ox + sx0),
                          st->canvas + (size_t)row * CANVAS_W + (size_t)sx0,
                          (size_t)(sx1 - sx0) * 4);
        }
    }
}

static void paint_mouse(window_t *win, int lx, int ly, uint8_t btns, uint8_t prev) {
    paint_state_t *st = (paint_state_t *)win->state;
    bool left_down = (btns & MOUSE_LEFT) && !(prev & MOUSE_LEFT);
    int cw = win->w - 2;
    int ch = win->h - TITLEBAR_H - 1;
    int tb_h = 44;

    if (left_down && ly < tb_h) {
        for (int i = 0; i < 12; i++) {
            if (lx >= 8 + i * 22 && lx < 26 + i * 22 && ly >= 12 && ly < 32) {
                st->color = k_swatches[i];
                st->eraser = false;
                return;
            }
        }
        static const int sizes[3] = { 2, 5, 9 };
        for (int i = 0; i < 3; i++) {
            if (lx >= 282 + i * 28 && lx < 306 + i * 28 && ly >= 10 && ly < 34) {
                st->brush_size = sizes[i];
                return;
            }
        }
        if (lx >= 372 && lx < 430 && ly >= 10 && ly < 34) {
            st->eraser = !st->eraser;
            return;
        }
        if (lx >= 436 && lx < 492 && ly >= 10 && ly < 34) {
            memset32(st->canvas, 0xFFFFFFFF, CANVAS_W * CANVAS_H);
            return;
        }
        return;
    }

    int ox = (cw - CANVAS_W) / 2;
    int oy = tb_h + (ch - tb_h - CANVAS_H) / 2;
    if (ox < 4) ox = 4;
    if (oy < tb_h + 4) oy = tb_h + 4;

    if (btns & MOUSE_LEFT) {
        int px = lx - ox;
        int py = ly - oy;
        if (px >= 0 && py >= 0 && px < CANVAS_W && py < CANVAS_H) {
            if (st->has_prev && !left_down) {
                paint_stroke(st, st->prev_x, st->prev_y, px, py);
            } else {
                paint_dot(st, px, py, st->eraser ? 0xFFFFFFFF : st->color);
            }
            st->prev_x = px;
            st->prev_y = py;
            st->has_prev = true;
        }
    } else {
        st->has_prev = false;
    }
}

static void paint_close(window_t *win) {
    paint_state_t *st = (paint_state_t *)win->state;
    if (st && st->canvas) {
        kfree(st->canvas);
        st->canvas = NULL;
    }
}

window_t *app_paint_open(int x, int y, int w, int h) {
    paint_state_t *st = (paint_state_t *)kcalloc(1, sizeof(paint_state_t));
    if (!st) return NULL;
    st->canvas = (uint32_t *)kmalloc(CANVAS_W * CANVAS_H * 4);
    if (!st->canvas) { kfree(st); return NULL; }
    memset32(st->canvas, 0xFFFFFFFF, CANVAS_W * CANVAS_H);
    st->color = 0xFF3B82F6;
    st->brush_size = 5;

    window_t *win = wm_create_window(APP_PAINT, "Paint Canvas", ICON_PAINT, x, y, w, h);
    if (!win) { kfree(st->canvas); kfree(st); return NULL; }
    win->state    = st;
    win->on_draw  = paint_draw;
    win->on_mouse = paint_mouse;
    win->on_close = paint_close;
    return win;
}
