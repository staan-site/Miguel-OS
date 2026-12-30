#include "mouse.h"
#include "keyboard.h"
#include "io.h"
#include "idt.h"
#include "pic.h"
#include "serial.h"

#define PS2_DATA 0x60
#define PS2_CMD  0x64
#define MOUSE_BUF_SIZE 128

static volatile mouse_event_t g_mouse_buf[MOUSE_BUF_SIZE];
static volatile uint32_t g_mouse_head = 0;
static volatile uint32_t g_mouse_tail = 0;

static volatile int32_t g_mouse_x = 512;
static volatile int32_t g_mouse_y = 384;
static volatile uint8_t g_mouse_btns = 0;
static int32_t g_max_w = 1024;
static int32_t g_max_h = 768;

static uint8_t g_cycle = 0;
static uint8_t g_pkt[3];

static void mouse_write(uint8_t val) {
    ps2_wait_write();
    outb(PS2_CMD, 0xD4);
    ps2_wait_write();
    outb(PS2_DATA, val);
}

static uint8_t mouse_read_ack(void) {
    if (ps2_wait_read()) {
        return inb(PS2_DATA);
    }
    return 0;
}

static void mouse_irq_handler(interrupt_frame_t *frame) {
    UNUSED(frame);
    uint8_t status = inb(PS2_CMD);
    if (!(status & 0x01) || !(status & 0x20)) {
        return;
    }

    uint8_t data = inb(PS2_DATA);
    if (g_cycle == 0) {
        if ((data & 0x08) == 0) {
            return; /* Out of sync; wait for byte with bit 3 set */
        }
        g_pkt[0] = data;
        g_cycle = 1;
        return;
    }

    g_pkt[g_cycle++] = data;
    if (g_cycle < 3) return;
    g_cycle = 0;

    uint8_t b0 = g_pkt[0];
    if (b0 & 0xC0) return; /* Ignore overflow packets */

    int32_t dx = (int32_t)g_pkt[1] - ((b0 & 0x10) ? 256 : 0);
    int32_t dy = (int32_t)g_pkt[2] - ((b0 & 0x20) ? 256 : 0);
    uint8_t btns = b0 & 0x07;

    int32_t nx = g_mouse_x + dx;
    int32_t ny = g_mouse_y - dy; /* PS/2 Y-axis points up; screen Y points down */
    nx = CLAMP(nx, 0, g_max_w - 1);
    ny = CLAMP(ny, 0, g_max_h - 1);

    g_mouse_x = nx;
    g_mouse_y = ny;
    g_mouse_btns = btns;

    uint32_t next = (g_mouse_head + 1) % MOUSE_BUF_SIZE;
    if (next != g_mouse_tail) {
        g_mouse_buf[g_mouse_head].x = nx;
        g_mouse_buf[g_mouse_head].y = ny;
        g_mouse_buf[g_mouse_head].dx = dx;
        g_mouse_buf[g_mouse_head].dy = -dy;
        g_mouse_buf[g_mouse_head].buttons = btns;
        g_mouse_head = next;
    }
}

void ps2_mouse_init(int32_t max_w, int32_t max_h) {
    g_max_w = (max_w > 0) ? max_w : 1024;
    g_max_h = (max_h > 0) ? max_h : 768;
    g_mouse_x = g_max_w / 2;
    g_mouse_y = g_max_h / 2;
    g_mouse_btns = 0;
    g_cycle = 0;

    /* Set defaults */
    mouse_write(0xF6);
    (void)mouse_read_ack();

    /* Enable data reporting */
    mouse_write(0xF4);
    uint8_t ack = mouse_read_ack();

    /* Drain any leftover bytes */
    for (int i = 0; i < 32; i++) {
        if ((inb(PS2_CMD) & 0x01) == 0) break;
        (void)inb(PS2_DATA);
    }

    irq_register_handler(12, mouse_irq_handler);
    pic_unmask(12);
    klog("[PS2] Mouse initialized (IRQ12, ack=0x%02x, bounds=%dx%d)", ack, g_max_w, g_max_h);
}

bool mouse_poll_event(mouse_event_t *out) {
    if (!out) return false;
    if (g_mouse_tail == g_mouse_head) return false;
    *out = g_mouse_buf[g_mouse_tail];
    g_mouse_tail = (g_mouse_tail + 1) % MOUSE_BUF_SIZE;
    return true;
}

void mouse_get_pos(int32_t *x, int32_t *y, uint8_t *buttons) {
    if (x) *x = g_mouse_x;
    if (y) *y = g_mouse_y;
    if (buttons) *buttons = g_mouse_btns;
}
