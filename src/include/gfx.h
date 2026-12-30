#ifndef MIGUEL_GFX_H
#define MIGUEL_GFX_H

#include "types.h"

typedef struct {
    int x;
    int y;
    int w;
    int h;
} rect_t;

enum {
    ICON_MIGUEL = 0,
    ICON_TERMINAL,
    ICON_FILES,
    ICON_NOTES,
    ICON_CALC,
    ICON_SYSMON,
    ICON_PAINT,
    ICON_SETTINGS,
    ICON_FOLDER,
    ICON_FILE,
    ICON_REBOOT,
    ICON_POWER,
    ICON_INFO,
    ICON_BROWSER
};

void     gfx_init(void);
void     gfx_set_clip(int x, int y, int w, int h);
void     gfx_push_clip(int x, int y, int w, int h);
void     gfx_pop_clip(void);
void     gfx_reset_clip(void);
rect_t   gfx_get_clip(void);

uint32_t gfx_lerp_color(uint32_t c0, uint32_t c1, int t, int max_t);
uint32_t gfx_blend_color(uint32_t bg, uint32_t fg, uint8_t alpha);
int      gfx_isqrt(int n);

void     gfx_put_pixel(int x, int y, uint32_t color);
void     gfx_blend_pixel(int x, int y, uint32_t color, uint8_t alpha);
void     gfx_fill_rect(int x, int y, int w, int h, uint32_t color);
void     gfx_fill_rect_alpha(int x, int y, int w, int h, uint32_t color, uint8_t alpha);
void     gfx_draw_rect(int x, int y, int w, int h, uint32_t color);
void     gfx_fill_rounded_rect(int x, int y, int w, int h, int r, uint32_t color);
void     gfx_fill_rounded_rect_alpha(int x, int y, int w, int h, int r, uint32_t color, uint8_t alpha);
void     gfx_draw_rounded_rect(int x, int y, int w, int h, int r, uint32_t color);
void     gfx_fill_gradient_v(int x, int y, int w, int h, uint32_t c_top, uint32_t c_bot);
void     gfx_draw_shadow(int x, int y, int w, int h, int radius, int spread);
void     gfx_draw_line(int x0, int y0, int x1, int y1, uint32_t color);
void     gfx_fill_circle(int cx, int cy, int r, uint32_t color);
void     gfx_fill_circle_alpha(int cx, int cy, int r, uint32_t color, uint8_t alpha);
void     gfx_draw_circle(int cx, int cy, int r, uint32_t color);

void     gfx_draw_char(int x, int y, char ch, uint32_t color);
void     gfx_draw_text(int x, int y, const char *str, uint32_t color);
void     gfx_draw_text_shadow(int x, int y, const char *str, uint32_t fg, uint32_t shadow);
void     gfx_draw_text_clipped(int x, int y, int max_w, const char *str, uint32_t color);

void     gfx_draw_miguel_logo(int x, int y, int size);
void     gfx_draw_app_icon(int icon_id, int x, int y, int size);
void     gfx_draw_cursor(int x, int y);

#endif /* MIGUEL_GFX_H */
