#include "desktop.h"
#include "gfx.h"
#include "font8x16.h"
#include "http.h"
#include "net.h"
#include "heap.h"
#include "string.h"
#include "serial.h"

#define BR_MAX_LINES 320
#define BR_MAX_COLS  96
#define BR_MAX_LINKS 48
#define BR_HIST_MAX  16

typedef struct {
    char     text[BR_MAX_COLS];
    uint32_t color;
    int      link_idx; /* -1 if plain text */
} br_line_t;

typedef struct {
    char href[256];
    int  line_idx;
} br_link_t;

typedef struct {
    char      url[256];
    int       url_len;
    bool      url_focused;
    char      title[64];
    char      status[96];
    br_line_t lines[BR_MAX_LINES];
    int       line_count;
    br_link_t links[BR_MAX_LINKS];
    int       link_count;
    int       scroll;
    char      history[BR_HIST_MAX][256];
    int       hist_count;
    int       hist_pos;
} browser_state_t;

static void br_clear(browser_state_t *st) {
    st->line_count = 0;
    st->link_count = 0;
    st->scroll = 0;
}

static void br_push_line(browser_state_t *st, const char *text, uint32_t color, int link_idx) {
    if (st->line_count >= BR_MAX_LINES) return;
    br_line_t *l = &st->lines[st->line_count++];
    strncpy(l->text, text, BR_MAX_COLS - 1);
    l->text[BR_MAX_COLS - 1] = '\0';
    l->color = color;
    l->link_idx = link_idx;
}

static void br_push_wrapped(browser_state_t *st, const char *text, int max_cols,
                            uint32_t color, int link_idx) {
    if (!text || !text[0]) {
        br_push_line(st, "", color, -1);
        return;
    }
    if (max_cols > BR_MAX_COLS - 1) max_cols = BR_MAX_COLS - 1;
    if (max_cols < 20) max_cols = 20;

    const char *p = text;
    while (*p && st->line_count < BR_MAX_LINES) {
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '\0') break;
        size_t rem = strlen(p);
        if ((int)rem <= max_cols) {
            br_push_line(st, p, color, link_idx);
            break;
        }
        int cut = max_cols;
        while (cut > 10 && p[cut] != ' ') cut--;
        if (cut <= 10) cut = max_cols;
        char chunk[BR_MAX_COLS];
        memcpy(chunk, p, (size_t)cut);
        chunk[cut] = '\0';
        br_push_line(st, chunk, color, link_idx);
        p += cut;
    }
}

static void br_resolve_href(const char *base_url, const char *href, char *out, size_t osz) {
    if (strncmp(href, "http://", 7) == 0 || strncmp(href, "https://", 8) == 0 ||
        strncmp(href, "miguel://", 9) == 0) {
        strncpy(out, href, osz - 1);
        out[osz - 1] = '\0';
        return;
    }
    if (strncmp(base_url, "http://", 7) == 0) {
        const char *host = base_url + 7;
        const char *slash = strchr(host, '/');
        size_t origin_len = slash ? (size_t)(slash - base_url) : strlen(base_url);
        if (href[0] == '/') {
            if (origin_len >= osz - 1) origin_len = osz - 2;
            memcpy(out, base_url, origin_len);
            out[origin_len] = '\0';
            strncat(out, href, osz - 1 - strlen(out));
            return;
        }
        strncpy(out, base_url, osz - 1);
        out[osz - 1] = '\0';
        char *last = strrchr(out + 7, '/');
        if (last) *(last + 1) = '\0';
        else strncat(out, "/", osz - 1 - strlen(out));
        strncat(out, href, osz - 1 - strlen(out));
        return;
    }
    strncpy(out, href, osz - 1);
    out[osz - 1] = '\0';
}

static char decode_entity(const char **pp) {
    const char *p = *pp;
    if (strncmp(p, "&amp;", 5) == 0)  { *pp += 4; return '&'; }
    if (strncmp(p, "&lt;", 4) == 0)   { *pp += 3; return '<'; }
    if (strncmp(p, "&gt;", 4) == 0)   { *pp += 3; return '>'; }
    if (strncmp(p, "&quot;", 6) == 0) { *pp += 5; return '"'; }
    if (strncmp(p, "&apos;", 6) == 0) { *pp += 5; return '\''; }
    if (strncmp(p, "&nbsp;", 6) == 0) { *pp += 5; return ' '; }
    if (strncmp(p, "&#39;", 5) == 0)  { *pp += 4; return '\''; }
    if (strncmp(p, "&#x27;", 6) == 0) { *pp += 5; return '\''; }
    return '&';
}

static void br_render_html(browser_state_t *st, const char *base_url,
                           const char *html, size_t len, int max_cols) {
    br_clear(st);
    strcpy(st->title, "Miguel Browser");

    bool in_head = false;
    bool in_script = false;
    bool in_style = false;
    bool in_title = false;
    bool in_heading = false;
    bool in_link = false;
    int  cur_link = -1;
    bool last_space = true;

    char line[BR_MAX_COLS];
    int  li = 0;
    char title_buf[64];
    int  ti = 0;

    #define FLUSH_LINE(col_val, lnk_val) do { \
        while (li > 0 && line[li - 1] == ' ') li--; \
        if (li > 0) { \
            line[li] = '\0'; \
            br_push_line(st, line, (col_val), (lnk_val)); \
            li = 0; \
        } \
        last_space = true; \
    } while (0)

    const char *p = html;
    const char *end = html + len;
    while (p < end && st->line_count < BR_MAX_LINES - 1) {
        if (*p == '<') {
            const char *tag_end = strchr(p, '>');
            if (!tag_end || tag_end >= end) break;
            char tag[256];
            size_t tlen = MIN((size_t)(tag_end - p - 1), sizeof(tag) - 1);
            memcpy(tag, p + 1, tlen);
            tag[tlen] = '\0';
            p = tag_end + 1;

            /* Lowercase tag name */
            char name[24];
            size_t ni = 0;
            bool closing = false;
            const char *tp = tag;
            while (*tp == ' ') tp++;
            if (*tp == '/') { closing = true; tp++; }
            while (*tp && *tp != ' ' && *tp != '/' && *tp != '\t' && *tp != '\n' && ni + 1 < sizeof(name)) {
                char ch = *tp++;
                if (ch >= 'A' && ch <= 'Z') ch = (char)(ch + 32);
                name[ni++] = ch;
            }
            name[ni] = '\0';

            if (strcmp(name, "head") == 0) {
                in_head = !closing;
            } else if (strcmp(name, "script") == 0) {
                in_script = !closing;
            } else if (strcmp(name, "style") == 0) {
                in_style = !closing;
            } else if (strcmp(name, "title") == 0) {
                in_title = !closing;
                if (closing && ti > 0) {
                    title_buf[ti] = '\0';
                    strncpy(st->title, title_buf, sizeof(st->title) - 1);
                }
            } else if (strcmp(name, "h1") == 0 || strcmp(name, "h2") == 0 || strcmp(name, "h3") == 0) {
                FLUSH_LINE(in_heading ? 0xFF38BDF8 : (in_link ? 0xFF7DD3FC : 0xFFE2E8F0),
                           in_link ? cur_link : -1);
                if (!closing) {
                    if (st->line_count > 0) br_push_line(st, "", 0xFFFFFFFF, -1);
                    in_heading = true;
                } else {
                    in_heading = false;
                    br_push_line(st, "", 0xFFFFFFFF, -1);
                }
            } else if (strcmp(name, "p") == 0 || strcmp(name, "div") == 0 ||
                       strcmp(name, "br") == 0 || strcmp(name, "tr") == 0) {
                FLUSH_LINE(in_heading ? 0xFF38BDF8 : (in_link ? 0xFF7DD3FC : 0xFFE2E8F0),
                           in_link ? cur_link : -1);
                if (strcmp(name, "p") == 0 && closing) {
                    br_push_line(st, "", 0xFFFFFFFF, -1);
                }
            } else if (strcmp(name, "li") == 0 && !closing) {
                FLUSH_LINE(0xFFE2E8F0, -1);
                line[li++] = ' '; line[li++] = '*'; line[li++] = ' ';
                last_space = true;
            } else if (strcmp(name, "a") == 0) {
                if (!closing) {
                    const char *hf = strstr(tag, "href=");
                    if (!hf) hf = strstr(tag, "HREF=");
                    if (hf && st->link_count < BR_MAX_LINKS) {
                        hf += 5;
                        char quote = 0;
                        if (*hf == '"' || *hf == '\'') quote = *hf++;
                        char raw_href[192];
                        size_t hi = 0;
                        while (*hf && ((quote && *hf != quote) || (!quote && *hf != ' ' && *hf != '>'))
                               && hi + 1 < sizeof(raw_href)) {
                            raw_href[hi++] = *hf++;
                        }
                        raw_href[hi] = '\0';
                        if (raw_href[0]) {
                            FLUSH_LINE(0xFFE2E8F0, -1);
                            cur_link = st->link_count++;
                            br_resolve_href(base_url, raw_href, st->links[cur_link].href,
                                            sizeof(st->links[cur_link].href));
                            st->links[cur_link].line_idx = st->line_count;
                            in_link = true;
                        }
                    }
                } else if (in_link) {
                    FLUSH_LINE(0xFF38BDF8, cur_link);
                    in_link = false;
                    cur_link = -1;
                }
            }
            continue;
        }

        char c = *p++;
        if (c == '&') {
            p--;
            c = decode_entity(&p);
            p++;
        }

        if (in_title) {
            if (c >= 0x20 && c <= 0x7E && ti + 1 < (int)sizeof(title_buf)) {
                title_buf[ti++] = c;
            }
            continue;
        }
        if (in_head || in_script || in_style) continue;

        if (c == '\r' || c == '\n' || c == '\t' || c == ' ') {
            if (!last_space && li > 0 && li + 1 < max_cols) {
                line[li++] = ' ';
                last_space = true;
            }
            continue;
        }
        if (c >= 0x20 && c <= 0x7E) {
            if (li >= max_cols) {
                int cut = li;
                while (cut > 10 && line[cut - 1] != ' ') cut--;
                if (cut > 10 && cut < li) {
                    char carry[BR_MAX_COLS];
                    int clen = li - cut;
                    memcpy(carry, line + cut, (size_t)clen);
                    li = cut;
                    FLUSH_LINE(in_heading ? 0xFF38BDF8 : (in_link ? 0xFF7DD3FC : 0xFFE2E8F0),
                               in_link ? cur_link : -1);
                    memcpy(line, carry, (size_t)clen);
                    li = clen;
                    last_space = false;
                } else {
                    FLUSH_LINE(in_heading ? 0xFF38BDF8 : (in_link ? 0xFF7DD3FC : 0xFFE2E8F0),
                               in_link ? cur_link : -1);
                }
            }
            line[li++] = c;
            last_space = false;
        }
    }

    FLUSH_LINE(in_heading ? 0xFF38BDF8 : (in_link ? 0xFF7DD3FC : 0xFFE2E8F0),
               in_link ? cur_link : -1);
    #undef FLUSH_LINE

    if (st->line_count == 0) {
        br_push_wrapped(st, html, max_cols, 0xFFE2E8F0, -1);
    }
}

static void br_load_home(browser_state_t *st) {
    br_clear(st);
    strcpy(st->title, "Miguel Browser - Home");
    strcpy(st->url, "miguel://home");
    st->url_len = (int)strlen(st->url);

    const net_state_t *ns = net_get_state();
    char sip[20], sgw[20], sdns[20], line[96];
    net_ip_to_str(ns->ip, sip, sizeof(sip));
    net_ip_to_str(ns->gateway, sgw, sizeof(sgw));
    net_ip_to_str(ns->dns, sdns, sizeof(sdns));

    br_push_line(st, "Miguel Web Browser 1.0", 0xFF38BDF8, -1);
    br_push_line(st, "======================", 0xFF0EA5E9, -1);
    br_push_line(st, "", 0xFFFFFFFF, -1);
    br_push_line(st, ns->dhcp_ok ? "Status : ONLINE (Live TCP/IP Internet Ready)"
                                 : "Status : OFFLINE (No DHCP lease - check NIC)",
                 ns->dhcp_ok ? 0xFF34D399 : 0xFFFBBF24, -1);
    snprintf(line, sizeof(line), "NIC    : %s", ns->ready ? ns->nic_name : "none");
    br_push_line(st, line, 0xFFE2E8F0, -1);
    snprintf(line, sizeof(line), "IPv4   : %s   GW: %s   DNS: %s", sip, sgw, sdns);
    br_push_line(st, line, 0xFFE2E8F0, -1);
    br_push_line(st, "", 0xFFFFFFFF, -1);
    br_push_line(st, "Click a link below or type any http:// URL above:", 0xFF94A3B8, -1);
    br_push_line(st, "", 0xFFFFFFFF, -1);

    const char *bookmarks[][2] = {
        { "[Example Domain]  http://example.com", "http://example.com" },
        { "[First Website]   http://info.cern.ch", "http://info.cern.ch" },
        { "[My Public IP]    http://api.ipify.org", "http://api.ipify.org" }
    };
    for (size_t i = 0; i < ARRAY_LEN(bookmarks); i++) {
        int lid = st->link_count++;
        strcpy(st->links[lid].href, bookmarks[i][1]);
        st->links[lid].line_idx = st->line_count;
        br_push_line(st, bookmarks[i][0], 0xFF7DD3FC, lid);
    }

    br_push_line(st, "", 0xFFFFFFFF, -1);
    br_push_line(st, "Note: Plain HTTP/1.1 is supported (TLS/HTTPS pending).", 0xFF64748B, -1);
    strcpy(st->status, "Ready | miguel://home");
}

static void br_navigate(window_t *win, const char *raw_url, bool push_hist) {
    browser_state_t *st = (browser_state_t *)win->state;
    if (!st || !raw_url || !raw_url[0]) return;

    if (strcmp(raw_url, "miguel://home") == 0) {
        br_load_home(st);
        snprintf(win->title, sizeof(win->title), "Browser - Home");
        if (push_hist && st->hist_count < BR_HIST_MAX) {
            strcpy(st->history[st->hist_count++], "miguel://home");
            st->hist_pos = st->hist_count - 1;
        }
        return;
    }

    strncpy(st->url, raw_url, sizeof(st->url) - 1);
    st->url[sizeof(st->url) - 1] = '\0';
    st->url_len = (int)strlen(st->url);
    snprintf(st->status, sizeof(st->status), "Loading %s ...", st->url);
    desktop_mark_dirty();

    http_response_t resp;
    if (!http_get(st->url, &resp, false)) {
        br_clear(st);
        br_push_line(st, "Could not load page", 0xFFF87171, -1);
        br_push_line(st, "", 0xFFFFFFFF, -1);
        br_push_line(st, resp.error[0] ? resp.error : "Network error", 0xFFE2E8F0, -1);
        br_push_line(st, "", 0xFFFFFFFF, -1);
        br_push_line(st, "Tip: Check network with 'ifconfig' or try http://example.com", 0xFF94A3B8, -1);
        snprintf(st->status, sizeof(st->status), "Error: %s", resp.error);
        klog("[BROWSER] failed %s err=%s", st->url, resp.error);
        http_response_free(&resp);
        return;
    }

    strncpy(st->url, resp.final_url, sizeof(st->url) - 1);
    st->url_len = (int)strlen(st->url);

    int max_cols = MAX(32, (win->w - 30) / FONT_W);
    if (resp.body && resp.body_len > 0) {
        if (strstr(resp.content_type, "text/plain") != NULL ||
            (resp.body[0] != '<' && strstr(resp.body, "<html") == NULL && strstr(resp.body, "<HTML") == NULL)) {
            br_clear(st);
            strcpy(st->title, st->url);
            char *p = resp.body;
            while (*p && st->line_count < BR_MAX_LINES) {
                char *nl = strchr(p, '\n');
                if (nl) *nl = '\0';
                br_push_wrapped(st, p, max_cols, 0xFFE2E8F0, -1);
                if (!nl) break;
                p = nl + 1;
            }
        } else {
            br_render_html(st, st->url, resp.body, resp.body_len, max_cols);
        }
    } else {
        br_clear(st);
        br_push_line(st, "(Empty response body)", 0xFF94A3B8, -1);
    }

    char sip[20];
    net_ip_to_str(resp.resolved_ip, sip, sizeof(sip));
    snprintf(st->status, sizeof(st->status), "HTTP %d | %s | %u B | %ums",
             resp.status_code, sip, (unsigned)resp.body_len, resp.elapsed_ms);
    char short_title[32];
    strncpy(short_title, st->title, sizeof(short_title) - 1);
    short_title[sizeof(short_title) - 1] = '\0';
    snprintf(win->title, sizeof(win->title), "Browser - %s", short_title);

    if (push_hist && st->hist_count < BR_HIST_MAX) {
        strcpy(st->history[st->hist_count++], st->url);
        st->hist_pos = st->hist_count - 1;
    }

    klog("[BROWSER] loaded %s status=%d bytes=%u ip=%s ms=%u",
         st->url, resp.status_code, (unsigned)resp.body_len, sip, resp.elapsed_ms);
    http_response_free(&resp);
}

static void browser_draw(window_t *win, int cx, int cy, int cw, int ch) {
    browser_state_t *st = (browser_state_t *)win->state;
    const mde_palette_t *pal = desktop_palette();
    gfx_fill_rect(cx, cy, cw, ch, pal->surface);

    /* Address toolbar */
    int tb_h = 34;
    gfx_fill_rect(cx, cy, cw, tb_h, pal->surface_alt);
    gfx_fill_rounded_rect(cx + 6, cy + 5, 34, 24, 5, pal->surface);
    gfx_draw_text(cx + 15, cy + 9, "<", pal->text);
    gfx_fill_rounded_rect(cx + 44, cy + 5, 34, 24, 5, pal->surface);
    gfx_draw_text(cx + 57, cy + 9, "R", pal->text);

    int go_w = 38;
    int url_x = cx + 84;
    int url_w = MAX(80, cw - 84 - go_w - 14);
    gfx_fill_rounded_rect(url_x, cy + 5, url_w, 24, 5, 0xFF0A0F1A);
    gfx_draw_rounded_rect(url_x, cy + 5, url_w, 24, 5,
                          st->url_focused ? pal->accent : pal->border);
    gfx_draw_text_clipped(url_x + 8, cy + 9, url_w - 16, st->url, 0xFFF1F5F9);

    int go_x = url_x + url_w + 6;
    gfx_fill_rounded_rect(go_x, cy + 5, go_w, 24, 5, pal->accent);
    gfx_draw_text(go_x + 11, cy + 9, "Go", 0xFFFFFFFF);

    /* Bookmarks bar */
    int bm_y = cy + tb_h;
    int bm_h = 26;
    gfx_fill_rect(cx, bm_y, cw, bm_h, pal->win_bg);
    gfx_fill_rect(cx, bm_y + bm_h - 1, cw, 1, pal->border);
    static const char *const bm_lbl[4] = { "Home", "example.com", "info.cern.ch", "ipify.org" };
    int bx = cx + 8;
    for (int i = 0; i < 4; i++) {
        int bw = (int)strlen(bm_lbl[i]) * FONT_W + 14;
        if (bx + bw > cx + cw - 6) break;
        gfx_fill_rounded_rect(bx, bm_y + 3, bw, 20, 4, pal->surface_alt);
        gfx_draw_text(bx + 7, bm_y + 5, bm_lbl[i], pal->accent);
        bx += bw + 6;
    }

    /* Rendered page viewport */
    int view_y = bm_y + bm_h + 4;
    int status_h = 24;
    int view_h = ch - (tb_h + bm_h + status_h + 8);
    int vis_rows = MAX(1, view_h / FONT_H);

    for (int r = 0; r < vis_rows; r++) {
        int idx = st->scroll + r;
        if (idx >= st->line_count) break;
        br_line_t *l = &st->lines[idx];
        int ry = view_y + r * FONT_H;
        gfx_draw_text_clipped(cx + 12, ry, cw - 24, l->text, l->color);
        if (l->link_idx >= 0 && l->text[0]) {
            int uw = MIN((int)strlen(l->text) * FONT_W, cw - 24);
            gfx_fill_rect(cx + 12, ry + FONT_H - 2, uw, 1, 0xFF38BDF8);
        }
    }

    /* Status bar */
    int sy = cy + ch - status_h;
    gfx_fill_rect(cx, sy, cw, status_h, pal->surface_alt);
    gfx_fill_rect(cx, sy, cw, 1, pal->border);
    gfx_draw_text_clipped(cx + 8, sy + 4, cw - 16, st->status, pal->text_dim);
}

static void browser_mouse(window_t *win, int lx, int ly, uint8_t btns, uint8_t prev) {
    browser_state_t *st = (browser_state_t *)win->state;
    if (!((btns & MOUSE_LEFT) && !(prev & MOUSE_LEFT))) return;
    int cw = win->w - 2;
    int ch = win->h - TITLEBAR_H - 1;

    if (ly < 34) {
        int go_w = 38;
        int url_w = MAX(80, cw - 84 - go_w - 14);
        int go_x = 84 + url_w + 6;
        if (lx >= 6 && lx < 40) {
            st->url_focused = false;
            if (st->hist_pos > 0) {
                st->hist_pos--;
                br_navigate(win, st->history[st->hist_pos], false);
            }
        } else if (lx >= 44 && lx < 78) {
            st->url_focused = false;
            br_navigate(win, st->url, false);
        } else if (lx >= 84 && lx < 84 + url_w) {
            st->url_focused = true;
        } else if (lx >= go_x && lx < go_x + go_w) {
            st->url_focused = false;
            br_navigate(win, st->url, true);
        }
        return;
    }

    st->url_focused = false;
    if (ly >= 34 && ly < 60) {
        static const char *const bm_lbl[4] = { "Home", "example.com", "info.cern.ch", "ipify.org" };
        static const char *const bm_url[4] = {
            "miguel://home", "http://example.com", "http://info.cern.ch", "http://api.ipify.org"
        };
        int bx = 8;
        for (int i = 0; i < 4; i++) {
            int bw = (int)strlen(bm_lbl[i]) * FONT_W + 14;
            if (lx >= bx && lx < bx + bw) {
                br_navigate(win, bm_url[i], true);
                return;
            }
            bx += bw + 6;
        }
        return;
    }

    /* Check clickable links in viewport */
    if (ly >= 64 && ly < ch - 24) {
        int row = (ly - 64) / FONT_H;
        int idx = st->scroll + row;
        if (idx >= 0 && idx < st->line_count && st->lines[idx].link_idx >= 0) {
            int lid = st->lines[idx].link_idx;
            if (lid >= 0 && lid < st->link_count) {
                br_navigate(win, st->links[lid].href, true);
            }
        }
    }
}

static void browser_key(window_t *win, const key_event_t *ev) {
    browser_state_t *st = (browser_state_t *)win->state;
    if (!ev->pressed) return;

    if (st->url_focused) {
        if (ev->keycode == KEY_ENTER) {
            st->url_focused = false;
            br_navigate(win, st->url, true);
        } else if (ev->keycode == KEY_BACKSPACE) {
            if (st->url_len > 0) st->url[--st->url_len] = '\0';
        } else if (ev->keycode == KEY_ESCAPE) {
            st->url_focused = false;
        } else if (ev->ascii >= 0x20 && ev->ascii <= 0x7E && st->url_len + 1 < (int)sizeof(st->url)) {
            st->url[st->url_len++] = ev->ascii;
            st->url[st->url_len] = '\0';
        }
        return;
    }

    if (ev->keycode == KEY_DOWN && st->scroll + 1 < st->line_count) st->scroll++;
    else if (ev->keycode == KEY_UP && st->scroll > 0) st->scroll--;
    else if (ev->keycode == KEY_PGDN) st->scroll = MIN(st->scroll + 10, MAX(0, st->line_count - 1));
    else if (ev->keycode == KEY_PGUP) st->scroll = MAX(0, st->scroll - 10);
    else if ((ev->modifiers & MOD_CTRL) && (ev->keycode == 'l' || ev->keycode == 'L')) {
        st->url_focused = true;
    }
}

window_t *app_browser_open(int x, int y, int w, int h) {
    browser_state_t *st = (browser_state_t *)kcalloc(1, sizeof(browser_state_t));
    if (!st) return NULL;
    window_t *win = wm_create_window(APP_BROWSER, "Browser", ICON_BROWSER, x, y, w, h);
    if (!win) { kfree(st); return NULL; }
    win->state    = st;
    win->on_draw  = browser_draw;
    win->on_mouse = browser_mouse;
    win->on_key   = browser_key;
    br_load_home(st);
    strcpy(st->history[0], "miguel://home");
    st->hist_count = 1;
    st->hist_pos = 0;
    return win;
}

void app_browser_open_url(const char *url) {
    window_t *win = wm_find_by_app(APP_BROWSER);
    if (!win) {
        win = app_browser_open(150, 38, 660, 500);
        if (!win) return;
    }
    wm_focus_window(win);
    if (url && url[0]) {
        br_navigate(win, url, true);
    }
}
