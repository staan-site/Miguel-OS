#include "fb.h"
#include "vmm.h"
#include "pmm.h"
#include "string.h"
#include "serial.h"

static fb_info_t g_fb;

bool fb_init(const mb2_tag_framebuffer_t *tag) {
    memset(&g_fb, 0, sizeof(g_fb));
    if (!tag || tag->framebuffer_type != MB2_FB_TYPE_RGB) {
        klog("[FB] Error: missing or non-RGB Multiboot2 framebuffer");
        return false;
    }
    if (tag->framebuffer_bpp != 32 && tag->framebuffer_bpp != 24) {
        klog("[FB] Error: unsupported bpp=%u", (unsigned)tag->framebuffer_bpp);
        return false;
    }

    uint64_t fb_size = (uint64_t)tag->framebuffer_pitch * (uint64_t)tag->framebuffer_height;
    void *mapped = vmm_map_mmio_2m(tag->framebuffer_addr, fb_size);
    if (!mapped) {
        klog("[FB] Error: failed to map framebuffer phys=0x%llx", (unsigned long long)tag->framebuffer_addr);
        return false;
    }

    size_t bb_bytes = (size_t)tag->framebuffer_width * (size_t)tag->framebuffer_height * 4;
    size_t bb_pages = ALIGN_UP(bb_bytes, PAGE_SIZE) / PAGE_SIZE;
    uint64_t bb_phys = pmm_alloc_contiguous(bb_pages);
    if (!bb_phys) {
        klog("[FB] Error: failed to allocate %zu bytes for backbuffer", bb_bytes);
        return false;
    }

    g_fb.phys_addr  = tag->framebuffer_addr;
    g_fb.virt_addr  = (uint8_t *)mapped;
    g_fb.backbuffer = (uint32_t *)(uintptr_t)bb_phys;
    g_fb.width      = tag->framebuffer_width;
    g_fb.height     = tag->framebuffer_height;
    g_fb.pitch      = tag->framebuffer_pitch;
    g_fb.bpp        = tag->framebuffer_bpp;
    g_fb.r_pos      = tag->red_field_position;
    g_fb.r_size     = tag->red_mask_size;
    g_fb.g_pos      = tag->green_field_position;
    g_fb.g_size     = tag->green_mask_size;
    g_fb.b_pos      = tag->blue_field_position;
    g_fb.b_size     = tag->blue_mask_size;
    g_fb.fast_xrgb  = (g_fb.bpp == 32 && g_fb.r_pos == 16 && g_fb.g_pos == 8 && g_fb.b_pos == 0);
    g_fb.ready      = true;

    memset32(g_fb.backbuffer, 0xFF0A1426, (size_t)g_fb.width * g_fb.height);
    klog("[FB] Ready: %ux%ux%u pitch=%u phys=0x%llx rgb=(%u,%u,%u) fast=%d",
         g_fb.width, g_fb.height, (unsigned)g_fb.bpp, g_fb.pitch,
         (unsigned long long)g_fb.phys_addr,
         (unsigned)g_fb.r_pos, (unsigned)g_fb.g_pos, (unsigned)g_fb.b_pos,
         g_fb.fast_xrgb ? 1 : 0);
    return true;
}

bool fb_is_ready(void) {
    return g_fb.ready;
}

uint32_t *fb_backbuffer(void) {
    return g_fb.backbuffer;
}

uint32_t fb_width(void) {
    return g_fb.width;
}

uint32_t fb_height(void) {
    return g_fb.height;
}

const fb_info_t *fb_get_info(void) {
    return &g_fb;
}

void fb_swap_rect(int x, int y, int w, int h) {
    if (!g_fb.ready) return;
    int x0 = MAX(x, 0);
    int y0 = MAX(y, 0);
    int x1 = MIN(x + w, (int)g_fb.width);
    int y1 = MIN(y + h, (int)g_fb.height);
    if (x1 <= x0 || y1 <= y0) return;

    uint32_t row_w = (uint32_t)(x1 - x0);
    if (g_fb.fast_xrgb) {
        size_t copy_bytes = (size_t)row_w * 4;
        for (int row = y0; row < y1; row++) {
            uint8_t *dst = g_fb.virt_addr + (size_t)row * g_fb.pitch + (size_t)x0 * 4;
            const uint32_t *src = g_fb.backbuffer + (size_t)row * g_fb.width + (size_t)x0;
            fast_memcpy64(dst, src, copy_bytes);
        }
    } else if (g_fb.bpp == 32) {
        for (int row = y0; row < y1; row++) {
            uint32_t *dst = (uint32_t *)(g_fb.virt_addr + (size_t)row * g_fb.pitch) + x0;
            const uint32_t *src = g_fb.backbuffer + (size_t)row * g_fb.width + x0;
            for (uint32_t col = 0; col < row_w; col++) {
                uint32_t c = src[col];
                uint32_t r = (c >> 16) & 0xFF;
                uint32_t g = (c >> 8) & 0xFF;
                uint32_t b = c & 0xFF;
                dst[col] = (r << g_fb.r_pos) | (g << g_fb.g_pos) | (b << g_fb.b_pos);
            }
        }
    } else {
        /* 24 bpp packing fallback */
        for (int row = y0; row < y1; row++) {
            uint8_t *dst = g_fb.virt_addr + (size_t)row * g_fb.pitch + (size_t)x0 * 3;
            const uint32_t *src = g_fb.backbuffer + (size_t)row * g_fb.width + x0;
            for (uint32_t col = 0; col < row_w; col++) {
                uint32_t c = src[col];
                uint32_t r = (c >> 16) & 0xFF;
                uint32_t g = (c >> 8) & 0xFF;
                uint32_t b = c & 0xFF;
                uint32_t packed = (r << g_fb.r_pos) | (g << g_fb.g_pos) | (b << g_fb.b_pos);
                dst[col * 3 + 0] = (uint8_t)(packed & 0xFF);
                dst[col * 3 + 1] = (uint8_t)((packed >> 8) & 0xFF);
                dst[col * 3 + 2] = (uint8_t)((packed >> 16) & 0xFF);
            }
        }
    }
}

void fb_swap(void) {
    if (!g_fb.ready) return;
    fb_swap_rect(0, 0, (int)g_fb.width, (int)g_fb.height);
}
