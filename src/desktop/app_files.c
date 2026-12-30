#include "desktop.h"
#include "gfx.h"
#include "font8x16.h"
#include "vfs.h"
#include "pit.h"
#include "heap.h"
#include "string.h"

#define FILES_MAX 48

typedef struct {
    char         cwd[VFS_PATH_MAX];
    vfs_dirent_t entries[FILES_MAX];
    int          count;
    int          selected;
    int          last_click;
    uint64_t     last_tick;
    int          counter;
    char         status[64];
} files_state_t;

static void files_reload(files_state_t *st) {
    st->count = vfs_list_dir(st->cwd, st->entries, FILES_MAX);
    if (st->count < 0) st->count = 0;
    if (st->selected >= st->count) st->selected = st->count - 1;
}

static void files_join(const char *dir, const char *name, char *out, size_t sz) {
    if (strcmp(dir, "/") == 0) {
        snprintf(out, sz, "/%s", name);
    } else {
        snprintf(out, sz, "%s/%s", dir, name);
    }
}

static void files_draw(window_t *win, int cx, int cy, int cw, int ch) {
    files_state_t *st = (files_state_t *)win->state;
    const mde_palette_t *pal = desktop_palette();
    gfx_fill_rect(cx, cy, cw, ch, pal->win_bg);

    /* Toolbar */
    int tb_h = 34;
    gfx_fill_rect(cx, cy, cw, tb_h, pal->surface_alt);
    gfx_fill_rect(cx, cy + tb_h - 1, cw, 1, pal->border);

    static const char *const btns[5] = { "Up", "Home", "+File", "+Dir", "Del" };
    int bx = cx + 6;
    for (int i = 0; i < 5; i++) {
        int bw = (i == 0) ? 36 : (i == 4 ? 40 : 54);
        uint32_t bg = (i == 4) ? 0xFF7F1D1D : pal->surface;
        uint32_t fg = (i == 4) ? 0xFFFCA5A5 : pal->text;
        gfx_fill_rounded_rect(bx, cy + 5, bw, 24, 5, bg);
        gfx_draw_rounded_rect(bx, cy + 5, bw, 24, 5, pal->border);
        int lw = (int)strlen(btns[i]) * FONT_W;
        gfx_draw_text(bx + (bw - lw) / 2, cy + 9, btns[i], fg);
        bx += bw + 6;
    }

    /* Path bar */
    int path_x = bx + 4;
    int path_w = cw - (path_x - cx) - 8;
    if (path_w > 40) {
        gfx_fill_rounded_rect(path_x, cy + 5, path_w, 24, 5, pal->surface);
        gfx_draw_text_clipped(path_x + 8, cy + 9, path_w - 14, st->cwd, pal->accent);
    }

    /* Column list */
    int list_y = cy + tb_h + 4;
    int row_h = 26;
    int status_h = 24;
    int max_rows = (ch - tb_h - status_h - 8) / row_h;

    if (st->count == 0) {
        gfx_draw_text(cx + 16, list_y + 12, "(Empty directory)", pal->text_dim);
    }
    for (int i = 0; i < st->count && i < max_rows; i++) {
        int ry = list_y + i * row_h;
        if (i == st->selected) {
            gfx_fill_rounded_rect_alpha(cx + 6, ry, cw - 12, row_h - 2, 5, pal->accent, 80);
        }
        gfx_draw_app_icon(st->entries[i].is_dir ? ICON_FOLDER : ICON_FILE, cx + 12, ry + 3, 18);
        gfx_draw_text_clipped(cx + 38, ry + 4, cw - 130, st->entries[i].name, pal->text);

        char meta[24];
        if (st->entries[i].is_dir) strcpy(meta, "<DIR>");
        else snprintf(meta, sizeof(meta), "%u B", (unsigned)st->entries[i].size);
        gfx_draw_text(cx + cw - 82, ry + 4, meta, pal->text_dim);
    }

    /* Status bar */
    int sy = cy + ch - status_h;
    gfx_fill_rect(cx, sy, cw, status_h, pal->surface_alt);
    gfx_fill_rect(cx, sy, cw, 1, pal->border);
    gfx_draw_text_clipped(cx + 10, sy + 4, cw - 20, st->status, pal->text_dim);
}

static void files_mouse(window_t *win, int lx, int ly, uint8_t btns, uint8_t prev) {
    files_state_t *st = (files_state_t *)win->state;
    if (!((btns & MOUSE_LEFT) && !(prev & MOUSE_LEFT))) return;

    int tb_h = 34;
    if (ly < tb_h) {
        int bx = 6;
        int widths[5] = { 36, 54, 54, 54, 40 };
        int hit = -1;
        for (int i = 0; i < 5; i++) {
            if (lx >= bx && lx < bx + widths[i] && ly >= 5 && ly < 29) {
                hit = i;
                break;
            }
            bx += widths[i] + 6;
        }
        if (hit == 0) {
            char parent[VFS_PATH_MAX];
            vfs_normalize_path(st->cwd, "..", parent, sizeof(parent));
            strncpy(st->cwd, parent, sizeof(st->cwd) - 1);
            st->selected = -1;
            files_reload(st);
            snprintf(st->status, sizeof(st->status), "%d item(s)", st->count);
        } else if (hit == 1) {
            strcpy(st->cwd, "/home/miguel");
            st->selected = -1;
            files_reload(st);
            snprintf(st->status, sizeof(st->status), "%d item(s)", st->count);
        } else if (hit == 2) {
            char name[32], full[VFS_PATH_MAX];
            snprintf(name, sizeof(name), "note_%d.txt", ++st->counter);
            files_join(st->cwd, name, full, sizeof(full));
            if (vfs_write_file(full, "New Miguel OS file\n", 19)) {
                files_reload(st);
                snprintf(st->status, sizeof(st->status), "Created %s", name);
            }
        } else if (hit == 3) {
            char name[32], full[VFS_PATH_MAX];
            snprintf(name, sizeof(name), "folder_%d", ++st->counter);
            files_join(st->cwd, name, full, sizeof(full));
            if (vfs_mkdir(full)) {
                files_reload(st);
                snprintf(st->status, sizeof(st->status), "Created %s/", name);
            }
        } else if (hit == 4 && st->selected >= 0 && st->selected < st->count) {
            char full[VFS_PATH_MAX];
            files_join(st->cwd, st->entries[st->selected].name, full, sizeof(full));
            if (vfs_delete(full)) {
                snprintf(st->status, sizeof(st->status), "Deleted %s", st->entries[st->selected].name);
                st->selected = -1;
                files_reload(st);
            } else {
                strcpy(st->status, "Delete failed (non-empty dir?)");
            }
        }
        return;
    }

    int row_h = 26;
    int idx = (ly - (tb_h + 4)) / row_h;
    if (idx >= 0 && idx < st->count) {
        uint64_t now = pit_get_ticks();
        st->selected = idx;
        if (st->last_click == idx && (now - st->last_tick) <= 60) {
            char full[VFS_PATH_MAX];
            files_join(st->cwd, st->entries[idx].name, full, sizeof(full));
            if (st->entries[idx].is_dir) {
                strncpy(st->cwd, full, sizeof(st->cwd) - 1);
                st->selected = -1;
                files_reload(st);
                snprintf(st->status, sizeof(st->status), "%d item(s)", st->count);
            } else {
                app_notes_open_file(full);
                snprintf(st->status, sizeof(st->status), "Opened %s in Notes", st->entries[idx].name);
            }
            st->last_click = -1;
        } else {
            st->last_click = idx;
            st->last_tick = now;
        }
    }
}

window_t *app_files_open(int x, int y, int w, int h) {
    files_state_t *st = (files_state_t *)kcalloc(1, sizeof(files_state_t));
    if (!st) return NULL;
    strcpy(st->cwd, "/home/miguel");
    st->selected = -1;
    st->last_click = -1;
    files_reload(st);
    snprintf(st->status, sizeof(st->status), "%d item(s) - double-click to open", st->count);

    window_t *win = wm_create_window(APP_FILES, "Files - RamFS", ICON_FILES, x, y, w, h);
    if (!win) { kfree(st); return NULL; }
    win->state    = st;
    win->on_draw  = files_draw;
    win->on_mouse = files_mouse;
    return win;
}
