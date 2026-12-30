#include "desktop.h"
#include "gfx.h"
#include "font8x16.h"
#include "heap.h"
#include "string.h"

#define CALC_SCALE 10000LL /* 4 decimal places fixed-point (zero SSE/FPU) */

typedef struct {
    int64_t acc;
    char    entry[24];
    int     entry_len;
    char    op;
    bool    new_entry;
    bool    has_error;
} calc_state_t;

static const char *const k_labels[20] = {
    "C",  "<-", "%",  "/",
    "7",  "8",  "9",  "*",
    "4",  "5",  "6",  "-",
    "1",  "2",  "3",  "+",
    "+/-","0",  ".",  "="
};

static int64_t parse_fixed(const char *s) {
    bool neg = false;
    if (*s == '-') { neg = true; s++; }
    int64_t whole = 0, frac = 0, scale = CALC_SCALE;
    while (*s >= '0' && *s <= '9') {
        whole = whole * 10 + (*s++ - '0');
    }
    if (*s == '.') {
        s++;
        while (*s >= '0' && *s <= '9' && scale > 1) {
            scale /= 10;
            frac += (*s++ - '0') * scale;
        }
    }
    int64_t v = whole * CALC_SCALE + frac;
    return neg ? -v : v;
}

static void format_fixed(int64_t v, char *out, size_t sz) {
    bool neg = v < 0;
    uint64_t mag = neg ? ((uint64_t)(-(v + 1)) + 1ULL) : (uint64_t)v;
    uint64_t whole = mag / (uint64_t)CALC_SCALE;
    uint64_t frac  = mag % (uint64_t)CALC_SCALE;

    if (frac == 0) {
        snprintf(out, sz, "%s%llu", neg ? "-" : "", (unsigned long long)whole);
    } else {
        char fbuf[8];
        snprintf(fbuf, sizeof(fbuf), "%04llu", (unsigned long long)frac);
        int fl = 4;
        while (fl > 0 && fbuf[fl - 1] == '0') fbuf[--fl] = '\0';
        snprintf(out, sz, "%s%llu.%s", neg ? "-" : "", (unsigned long long)whole, fbuf);
    }
}

static void calc_apply(calc_state_t *st, int64_t rhs) {
    if (st->op == 0) {
        st->acc = rhs;
        return;
    }
    switch (st->op) {
        case '+': st->acc += rhs; break;
        case '-': st->acc -= rhs; break;
        case '*': st->acc = (st->acc * rhs) / CALC_SCALE; break;
        case '/':
            if (rhs == 0) { st->has_error = true; st->acc = 0; }
            else st->acc = (st->acc * CALC_SCALE) / rhs;
            break;
        case '%':
            st->acc = (st->acc * rhs) / (100LL * CALC_SCALE);
            break;
    }
}

static void calc_press(calc_state_t *st, const char *btn) {
    if (strcmp(btn, "C") == 0) {
        st->acc = 0;
        strcpy(st->entry, "0");
        st->entry_len = 1;
        st->op = 0;
        st->new_entry = true;
        st->has_error = false;
        return;
    }
    if (st->has_error) return;

    if (strcmp(btn, "<-") == 0) {
        if (!st->new_entry && st->entry_len > 1) {
            st->entry[--st->entry_len] = '\0';
        } else {
            strcpy(st->entry, "0");
            st->entry_len = 1;
            st->new_entry = true;
        }
        return;
    }

    if (strcmp(btn, "+/-") == 0) {
        if (st->entry[0] == '-') {
            memmove(st->entry, st->entry + 1, strlen(st->entry));
            st->entry_len--;
        } else if (strcmp(st->entry, "0") != 0 && st->entry_len < 20) {
            memmove(st->entry + 1, st->entry, strlen(st->entry) + 1);
            st->entry[0] = '-';
            st->entry_len++;
        }
        return;
    }

    if (btn[0] >= '0' && btn[0] <= '9') {
        if (st->new_entry || strcmp(st->entry, "0") == 0) {
            st->entry[0] = btn[0];
            st->entry[1] = '\0';
            st->entry_len = 1;
            st->new_entry = false;
        } else if (st->entry_len < 16) {
            st->entry[st->entry_len++] = btn[0];
            st->entry[st->entry_len] = '\0';
        }
        return;
    }

    if (strcmp(btn, ".") == 0) {
        if (st->new_entry) {
            strcpy(st->entry, "0.");
            st->entry_len = 2;
            st->new_entry = false;
        } else if (!strchr(st->entry, '.') && st->entry_len < 16) {
            st->entry[st->entry_len++] = '.';
            st->entry[st->entry_len] = '\0';
        }
        return;
    }

    if (strcmp(btn, "=") == 0) {
        int64_t rhs = parse_fixed(st->entry);
        calc_apply(st, rhs);
        st->op = 0;
        if (st->has_error) {
            strcpy(st->entry, "Div by 0");
        } else {
            format_fixed(st->acc, st->entry, sizeof(st->entry));
        }
        st->entry_len = (int)strlen(st->entry);
        st->new_entry = true;
        return;
    }

    /* Operator */
    int64_t cur = parse_fixed(st->entry);
    if (!st->new_entry) {
        calc_apply(st, cur);
        if (st->has_error) {
            strcpy(st->entry, "Div by 0");
            st->entry_len = (int)strlen(st->entry);
            st->op = 0;
            return;
        }
        format_fixed(st->acc, st->entry, sizeof(st->entry));
        st->entry_len = (int)strlen(st->entry);
    } else if (st->op == 0) {
        st->acc = cur;
    }
    st->op = btn[0];
    st->new_entry = true;
}

static void calc_draw(window_t *win, int cx, int cy, int cw, int ch) {
    calc_state_t *st = (calc_state_t *)win->state;
    const mde_palette_t *pal = desktop_palette();
    gfx_fill_rect(cx, cy, cw, ch, pal->win_bg);

    /* Display box */
    int dx = cx + 12, dy = cy + 12, dw = cw - 24, dh = 56;
    gfx_fill_rounded_rect(dx, dy, dw, dh, 8, pal->surface);
    gfx_draw_rounded_rect(dx, dy, dw, dh, 8, pal->border);

    if (st->op != 0 && !st->has_error) {
        char op_str[4] = { st->op, '\0' };
        gfx_draw_text(dx + 10, dy + 8, op_str, pal->accent);
    }

    int tw = (int)strlen(st->entry) * FONT_W;
    gfx_draw_text(dx + dw - tw - 12, dy + 24, st->entry,
                  st->has_error ? 0xFFF87171 : pal->text);

    /* 5x4 keypad */
    int gx = cx + 12, gy = dy + dh + 12;
    int bw = (cw - 24 - 3 * 8) / 4;
    int bh = (ch - (dh + 36) - 4 * 8) / 5;

    for (int i = 0; i < 20; i++) {
        int r = i / 4, c = i % 4;
        int bx = gx + c * (bw + 8);
        int by = gy + r * (bh + 8);
        uint32_t bg = pal->surface_alt;
        uint32_t fg = pal->text;
        if (i == 19) { bg = 0xFF0EA5E9; fg = 0xFFFFFFFF; }
        else if (c == 3) { bg = 0xFFF97316; fg = 0xFFFFFFFF; }
        else if (r == 0) { bg = 0xFF334155; fg = 0xFFF8FAFC; }

        gfx_fill_rounded_rect(bx, by, bw, bh, 6, bg);
        const char *lbl = k_labels[i];
        int lw = (int)strlen(lbl) * FONT_W;
        gfx_draw_text(bx + (bw - lw) / 2, by + (bh - FONT_H) / 2, lbl, fg);
    }
}

static void calc_mouse(window_t *win, int lx, int ly, uint8_t btns, uint8_t prev) {
    calc_state_t *st = (calc_state_t *)win->state;
    if (!((btns & MOUSE_LEFT) && !(prev & MOUSE_LEFT))) return;

    int cw = win->w - 2;
    int ch = win->h - TITLEBAR_H - 1;
    int dh = 56;
    int gx = 12, gy = 12 + dh + 12;
    int bw = (cw - 24 - 3 * 8) / 4;
    int bh = (ch - (dh + 36) - 4 * 8) / 5;

    for (int i = 0; i < 20; i++) {
        int r = i / 4, c = i % 4;
        int bx = gx + c * (bw + 8);
        int by = gy + r * (bh + 8);
        if (lx >= bx && ly >= by && lx < bx + bw && ly < by + bh) {
            calc_press(st, k_labels[i]);
            return;
        }
    }
}

static void calc_key(window_t *win, const key_event_t *ev) {
    calc_state_t *st = (calc_state_t *)win->state;
    if (!ev->pressed) return;
    if (ev->keycode == KEY_ENTER || ev->ascii == '=') calc_press(st, "=");
    else if (ev->keycode == KEY_BACKSPACE) calc_press(st, "<-");
    else if (ev->ascii == 'c' || ev->ascii == 'C') calc_press(st, "C");
    else if (ev->ascii >= '0' && ev->ascii <= '9') {
        char s[2] = { ev->ascii, '\0' };
        calc_press(st, s);
    } else if (ev->ascii == '.' || ev->ascii == '+' || ev->ascii == '-' ||
               ev->ascii == '*' || ev->ascii == '/' || ev->ascii == '%') {
        char s[2] = { ev->ascii, '\0' };
        calc_press(st, s);
    }
}

window_t *app_calc_open(int x, int y, int w, int h) {
    calc_state_t *st = (calc_state_t *)kcalloc(1, sizeof(calc_state_t));
    if (!st) return NULL;
    strcpy(st->entry, "0");
    st->entry_len = 1;
    st->new_entry = true;

    window_t *win = wm_create_window(APP_CALC, "Calculator", ICON_CALC, x, y, w, h);
    if (!win) { kfree(st); return NULL; }
    win->state    = st;
    win->on_draw  = calc_draw;
    win->on_mouse = calc_mouse;
    win->on_key   = calc_key;
    return win;
}
