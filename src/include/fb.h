#ifndef MIGUEL_FB_H
#define MIGUEL_FB_H

#include "types.h"
#include "multiboot2.h"

typedef struct {
    uint64_t phys_addr;
    uint8_t *virt_addr;
    uint32_t *backbuffer;
    uint32_t width;
    uint32_t height;
    uint32_t pitch;
    uint8_t  bpp;
    uint8_t  r_pos;
    uint8_t  r_size;
    uint8_t  g_pos;
    uint8_t  g_size;
    uint8_t  b_pos;
    uint8_t  b_size;
    bool     fast_xrgb;
    bool     ready;
} fb_info_t;

bool             fb_init(const mb2_tag_framebuffer_t *tag);
bool             fb_is_ready(void);
uint32_t        *fb_backbuffer(void);
uint32_t         fb_width(void);
uint32_t         fb_height(void);
const fb_info_t *fb_get_info(void);
void             fb_swap(void);
void             fb_swap_rect(int x, int y, int w, int h);

#endif /* MIGUEL_FB_H */
