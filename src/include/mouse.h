#ifndef MIGUEL_MOUSE_H
#define MIGUEL_MOUSE_H

#include "types.h"

#define MOUSE_LEFT   0x01
#define MOUSE_RIGHT  0x02
#define MOUSE_MIDDLE 0x04

typedef struct {
    int32_t x;
    int32_t y;
    int32_t dx;
    int32_t dy;
    uint8_t buttons;
} mouse_event_t;

void    ps2_mouse_init(int32_t max_w, int32_t max_h);
bool    mouse_poll_event(mouse_event_t *out);
void    mouse_get_pos(int32_t *x, int32_t *y, uint8_t *buttons);

#endif /* MIGUEL_MOUSE_H */
