#ifndef MIGUEL_DESKTOP_H
#define MIGUEL_DESKTOP_H

#include "types.h"
#include "keyboard.h"
#include "mouse.h"

#define MAX_WINDOWS     16
#define TITLEBAR_H      30
#define TASKBAR_H       44

typedef enum {
    APP_TERMINAL = 0,
    APP_FILES,
    APP_NOTES,
    APP_CALC,
    APP_SYSMON,
    APP_PAINT,
    APP_SETTINGS,
    APP_BROWSER,
    APP_COUNT
} app_type_t;

typedef struct {
    const char *name;
    uint32_t    wall_top;
    uint32_t    wall_bot;
    uint32_t    wall_glow;
    uint32_t    accent;
} mde_theme_t;

typedef struct {
    uint32_t win_bg;
    uint32_t title_bg;
    uint32_t title_inactive;
    uint32_t border;
    uint32_t border_focus;
    uint32_t text;
    uint32_t text_dim;
    uint32_t surface;
    uint32_t surface_alt;
    uint32_t accent;
    bool     dark;
} mde_palette_t;

struct window;

typedef void (*win_draw_fn)(struct window *win, int cx, int cy, int cw, int ch);
typedef void (*win_mouse_fn)(struct window *win, int lx, int ly, uint8_t buttons, uint8_t prev_buttons);
typedef void (*win_key_fn)(struct window *win, const key_event_t *ev);
typedef void (*win_close_fn)(struct window *win);

typedef struct window {
    int          id;
    app_type_t   app_type;
    char         title[64];
    int          icon_id;
    int          x, y, w, h;
    int          save_x, save_y, save_w, save_h;
    bool         visible;
    bool         minimized;
    bool         maximized;
    bool         focused;
    win_draw_fn  on_draw;
    win_mouse_fn on_mouse;
    win_key_fn   on_key;
    win_close_fn on_close;
    void        *state;
} window_t;

void                 desktop_run(void);
void                 desktop_mark_dirty(void);
const mde_palette_t *desktop_palette(void);
int                  desktop_theme_index(void);
void                 desktop_set_theme(int idx);
int                  desktop_theme_count(void);
const mde_theme_t   *desktop_get_theme(int idx);
bool                 desktop_is_dark(void);
void                 desktop_set_dark(bool dark);

window_t *wm_create_window(app_type_t app, const char *title, int icon_id,
                           int x, int y, int w, int h);
void      wm_focus_window(window_t *win);
void      wm_close_window(window_t *win);
window_t *wm_find_by_app(app_type_t app);
void      wm_open_app(app_type_t app);

/* App constructors */
window_t *app_terminal_open(int x, int y, int w, int h);
window_t *app_files_open(int x, int y, int w, int h);
window_t *app_notes_open(int x, int y, int w, int h);
void      app_notes_open_file(const char *path);
window_t *app_calc_open(int x, int y, int w, int h);
window_t *app_sysmon_open(int x, int y, int w, int h);
window_t *app_paint_open(int x, int y, int w, int h);
window_t *app_settings_open(int x, int y, int w, int h, int initial_tab);
window_t *app_browser_open(int x, int y, int w, int h);
void      app_browser_open_url(const char *url);

#endif /* MIGUEL_DESKTOP_H */
