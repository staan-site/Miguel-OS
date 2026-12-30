#ifndef MIGUEL_KEYBOARD_H
#define MIGUEL_KEYBOARD_H

#include "types.h"

#define MOD_SHIFT   0x01
#define MOD_CTRL    0x02
#define MOD_ALT     0x04
#define MOD_CAPS    0x08

enum {
    KEY_NONE = 0,
    KEY_ESCAPE = 0x100,
    KEY_BACKSPACE,
    KEY_TAB,
    KEY_ENTER,
    KEY_UP,
    KEY_DOWN,
    KEY_LEFT,
    KEY_RIGHT,
    KEY_HOME,
    KEY_END,
    KEY_PGUP,
    KEY_PGDN,
    KEY_DELETE,
    KEY_F1, KEY_F2, KEY_F3, KEY_F4, KEY_F5, KEY_F6,
    KEY_F7, KEY_F8, KEY_F9, KEY_F10, KEY_F11, KEY_F12
};

typedef struct {
    uint16_t keycode;
    char     ascii;
    uint8_t  modifiers;
    bool     pressed;
} key_event_t;

void    ps2_init(void);
void    ps2_wait_write(void);
bool    ps2_wait_read(void);
bool    keyboard_poll_event(key_event_t *out);
uint8_t keyboard_get_modifiers(void);

#endif /* MIGUEL_KEYBOARD_H */
