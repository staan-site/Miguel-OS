#include "desktop.h"
#include "gfx.h"
#include "font8x16.h"
#include "vfs.h"
#include "heap.h"
#include "pit.h"
#include "string.h"

#define NOTES_BUF_SIZE 8192

typedef struct {
    char   path[VFS_PATH_MAX];
    char   buf[NOTES_BUF_SIZE];
    size_t len;
    size_t cursor;
    bool   dirty;
    char   status[64];
} notes_state_t;

static void notes_load(notes_state_t *st, const char *path) {
    strncpy(st->path, path, sizeof(st->path) - 1);
    st->path[sizeof(st->path) - 1] = '\0';
    size_t read_len = 0;
    if (vfs_read_file(st->path, st->buf, sizeof(st->buf), &read_len)) {
        st->len = MIN(read_len, sizeof(st->buf) - 1);
        st->buf[st->len] = '\0';
        st->cursor = st->len;
        st->dirty = false;
        snprintf(st->status, sizeof(st->status), "Loaded %u bytes", (unsigned)st->len);
    } else {
        st->buf[0] = '\0';
        st->len = 0;
        st->cursor = 0;
        st->dirty = false;
        strcpy(st->status, "New unsaved file");
    }
}

static void notes_save(notes_state_t *st) {
    if (vfs_write_file(st->path, st->buf, st->len)) {
        st->dirty = false;
        snprintf(st->status, sizeof(st->status), "Saved %u bytes", (unsigned)st->len);
    } else {
        strcpy(st->status, "Save failed!");
    }
}

static void notes_draw(window_t *win, int cx, int cy, int cw, int ch) {
    notes_state_t *st = (notes_state_t *)win->state;
    const mde_palette_t *pal = desktop_palette();
    gfx_fill_rect(cx, cy, cw, ch, pal->surface);

    /* Toolbar */
    int tb_h = 34;
    gfx_fill_rect(cx, cy, cw, tb_h, pal->surface_alt);
    gfx_fill_rect(cx, cy + tb_h - 1, cw, 1, pal->border);

    static const char *const btns[3] = { "New", "Save", "Load" };
    int bx = cx + 6;
    for (int i = 0; i < 3; i++) {
        int bw = (i == 0) ? 38 : 46;
        gfx_fill_rounded_rect(bx, cy + 5, bw, 24, 5, (i == 1) ? 0xFF0284C7 : pal->surface);
        gfx_draw_rounded_rect(bx, cy + 5, bw, 24, 5, pal->border);
        int lw = (int)strlen(btns[i]) * FONT_W;
        gfx_draw_text(bx + (bw - lw) / 2, cy + 9, btns[i], (i == 1) ? 0xFFFFFFFF : pal->text);
        bx += bw + 6;
    }
    const char *base = strrchr(st->path, '/');
    base = base ? (base + 1) : st->path;
    gfx_draw_text_clipped(bx + 4, cy + 9, cw - (bx - cx) - 10, base, pal->accent);

    /* Text editor area */
    int status_h = 24;
    int ex = cx + 8;
    int ey = cy + tb_h + 6;
    int max_cols = MAX(1, (cw - 16) / FONT_W);
    int max_rows = MAX(1, (ch - tb_h - status_h - 10) / FONT_H);

    int col = 0, row = 0;
    int cur_rx = ex, cur_ry = ey;
    for (size_t i = 0; i <= st->len; i++) {
        if (i == st->cursor) {
            cur_rx = ex + col * FONT_W;
            cur_ry = ey + row * FONT_H;
        }
        if (i == st->len) break;
        char c = st->buf[i];
        if (c == '\n') {
            col = 0;
            row++;
        } else {
            if (col >= max_cols) {
                col = 0;
                row++;
            }
            if (row < max_rows) {
                gfx_draw_char(ex + col * FONT_W, ey + row * FONT_H, c, pal->text);
            }
            col++;
        }
    }

    if (win->focused && ((pit_get_ticks() / 35) & 1) == 0 && cur_ry + FONT_H <= cy + ch - status_h) {
        gfx_fill_rect(cur_rx, cur_ry + 1, 2, FONT_H - 2, pal->accent);
    }

    /* Status bar */
    int sy = cy + ch - status_h;
    gfx_fill_rect(cx, sy, cw, status_h, pal->surface_alt);
    gfx_fill_rect(cx, sy, cw, 1, pal->border);
    char foot[96];
    snprintf(foot, sizeof(foot), "%s%s | %u B", st->dirty ? "* " : "", st->status, (unsigned)st->len);
    gfx_draw_text_clipped(cx + 8, sy + 4, cw - 16, foot, pal->text_dim);
}

static void notes_mouse(window_t *win, int lx, int ly, uint8_t btns, uint8_t prev) {
    notes_state_t *st = (notes_state_t *)win->state;
    if (!((btns & MOUSE_LEFT) && !(prev & MOUSE_LEFT))) return;
    if (ly < 34 && ly >= 5 && ly < 29) {
        if (lx >= 6 && lx < 44) {
            strcpy(st->path, "/home/miguel/untitled.txt");
            st->buf[0] = '\0';
            st->len = 0;
            st->cursor = 0;
            st->dirty = true;
            strcpy(st->status, "New note");
        } else if (lx >= 50 && lx < 96) {
            notes_save(st);
        } else if (lx >= 102 && lx < 148) {
            notes_load(st, st->path);
        }
    }
}

static void notes_key(window_t *win, const key_event_t *ev) {
    notes_state_t *st = (notes_state_t *)win->state;
    if (!ev->pressed) return;

    if ((ev->modifiers & MOD_CTRL) && (ev->keycode == 's' || ev->keycode == 'S')) {
        notes_save(st);
        return;
    }

    if (ev->keycode == KEY_LEFT) {
        if (st->cursor > 0) st->cursor--;
    } else if (ev->keycode == KEY_RIGHT) {
        if (st->cursor < st->len) st->cursor++;
    } else if (ev->keycode == KEY_HOME) {
        while (st->cursor > 0 && st->buf[st->cursor - 1] != '\n') st->cursor--;
    } else if (ev->keycode == KEY_END) {
        while (st->cursor < st->len && st->buf[st->cursor] != '\n') st->cursor++;
    } else if (ev->keycode == KEY_BACKSPACE) {
        if (st->cursor > 0) {
            memmove(st->buf + st->cursor - 1, st->buf + st->cursor, st->len - st->cursor + 1);
            st->cursor--;
            st->len--;
            st->dirty = true;
        }
    } else if (ev->keycode == KEY_DELETE) {
        if (st->cursor < st->len) {
            memmove(st->buf + st->cursor, st->buf + st->cursor + 1, st->len - st->cursor);
            st->len--;
            st->dirty = true;
        }
    } else if (ev->keycode == KEY_ENTER) {
        if (st->len + 1 < NOTES_BUF_SIZE) {
            memmove(st->buf + st->cursor + 1, st->buf + st->cursor, st->len - st->cursor + 1);
            st->buf[st->cursor++] = '\n';
            st->len++;
            st->dirty = true;
        }
    } else if (ev->ascii >= 0x20 && ev->ascii <= 0x7E) {
        if (st->len + 1 < NOTES_BUF_SIZE) {
            memmove(st->buf + st->cursor + 1, st->buf + st->cursor, st->len - st->cursor + 1);
            st->buf[st->cursor++] = ev->ascii;
            st->len++;
            st->dirty = true;
        }
    }
}

window_t *app_notes_open(int x, int y, int w, int h) {
    notes_state_t *st = (notes_state_t *)kcalloc(1, sizeof(notes_state_t));
    if (!st) return NULL;
    notes_load(st, "/home/miguel/notes.txt");

    window_t *win = wm_create_window(APP_NOTES, "Notes", ICON_NOTES, x, y, w, h);
    if (!win) { kfree(st); return NULL; }
    win->state    = st;
    win->on_draw  = notes_draw;
    win->on_mouse = notes_mouse;
    win->on_key   = notes_key;
    return win;
}

void app_notes_open_file(const char *path) {
    if (!path) return;
    window_t *win = wm_find_by_app(APP_NOTES);
    if (!win) {
        win = app_notes_open(200, 56, 480, 420);
        if (!win) return;
    }
    notes_state_t *st = (notes_state_t *)win->state;
    if (st) {
        notes_load(st, path);
        const char *base = strrchr(path, '/');
        base = base ? (base + 1) : path;
        snprintf(win->title, sizeof(win->title), "Notes - %s", base);
    }
    wm_focus_window(win);
}
