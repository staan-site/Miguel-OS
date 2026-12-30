#include "keyboard.h"
#include "io.h"
#include "idt.h"
#include "pic.h"
#include "serial.h"

#define PS2_DATA 0x60
#define PS2_CMD  0x64
#define KBD_BUF_SIZE 128

static volatile key_event_t g_kbd_buf[KBD_BUF_SIZE];
static volatile uint32_t g_kbd_head = 0;
static volatile uint32_t g_kbd_tail = 0;

static bool g_lshift = false, g_rshift = false;
static bool g_lctrl  = false, g_rctrl  = false;
static bool g_lalt   = false, g_ralt   = false;
static bool g_caps   = false;
static bool g_ext    = false;

static const char sc_normal[128] = {
    0,  27, '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=', '\b',
    '\t', 'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']', '\n',
    0, 'a', 's', 'd', 'f', 'g', 'h', 'j', 'k', 'l', ';', '\'', '`',
    0, '\\', 'z', 'x', 'c', 'v', 'b', 'n', 'm', ',', '.', '/', 0,
    '*', 0, ' ', 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, /* F1..F10 */
    0, 0, 0, 0, 0, '-', 0, 0, 0, '+', 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
};

static const char sc_shift[128] = {
    0,  27, '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', '_', '+', '\b',
    '\t', 'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', '{', '}', '\n',
    0, 'A', 'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L', ':', '"', '~',
    0, '|', 'Z', 'X', 'C', 'V', 'B', 'N', 'M', '<', '>', '?', 0,
    '*', 0, ' ', 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, '-', 0, 0, 0, '+', 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
};

void ps2_wait_write(void) {
    for (int i = 0; i < 100000; i++) {
        if ((inb(PS2_CMD) & 0x02) == 0) return;
        cpu_relax();
    }
}

bool ps2_wait_read(void) {
    for (int i = 0; i < 100000; i++) {
        if ((inb(PS2_CMD) & 0x01) != 0) return true;
        cpu_relax();
    }
    return false;
}

static void kbd_push(key_event_t ev) {
    uint32_t next = (g_kbd_head + 1) % KBD_BUF_SIZE;
    if (next != g_kbd_tail) {
        g_kbd_buf[g_kbd_head] = ev;
        g_kbd_head = next;
    }
}

uint8_t keyboard_get_modifiers(void) {
    uint8_t m = 0;
    if (g_lshift || g_rshift) m |= MOD_SHIFT;
    if (g_lctrl  || g_rctrl)  m |= MOD_CTRL;
    if (g_lalt   || g_ralt)   m |= MOD_ALT;
    if (g_caps)               m |= MOD_CAPS;
    return m;
}

static void keyboard_irq_handler(interrupt_frame_t *frame) {
    UNUSED(frame);
    uint8_t status = inb(PS2_CMD);
    if (!(status & 0x01) || (status & 0x20)) {
        return; /* No keyboard byte or byte belongs to AUX mouse */
    }

    uint8_t sc = inb(PS2_DATA);
    if (sc == 0xE0) {
        g_ext = true;
        return;
    }
    if (sc == 0xFA || sc == 0xFE || sc == 0xAA || sc == 0xE1) {
        return;
    }

    bool released = (sc & 0x80) != 0;
    uint8_t code = sc & 0x7F;
    bool ext = g_ext;
    g_ext = false;

    if (ext) {
        if (code == 0x1D) { g_rctrl = !released; return; }
        if (code == 0x38) { g_ralt  = !released; return; }

        key_event_t ev = { 0, 0, keyboard_get_modifiers(), !released };
        switch (code) {
            case 0x48: ev.keycode = KEY_UP; break;
            case 0x50: ev.keycode = KEY_DOWN; break;
            case 0x4B: ev.keycode = KEY_LEFT; break;
            case 0x4D: ev.keycode = KEY_RIGHT; break;
            case 0x47: ev.keycode = KEY_HOME; break;
            case 0x4F: ev.keycode = KEY_END; break;
            case 0x49: ev.keycode = KEY_PGUP; break;
            case 0x51: ev.keycode = KEY_PGDN; break;
            case 0x53: ev.keycode = KEY_DELETE; break;
            case 0x1C: ev.keycode = KEY_ENTER; ev.ascii = '\n'; break;
            case 0x35: ev.keycode = '/'; ev.ascii = '/'; break;
            default: return;
        }
        kbd_push(ev);
        return;
    }

    if (code == 0x2A) { g_lshift = !released; return; }
    if (code == 0x36) { g_rshift = !released; return; }
    if (code == 0x1D) { g_lctrl  = !released; return; }
    if (code == 0x38) { g_lalt   = !released; return; }
    if (code == 0x3A) {
        if (!released) g_caps = !g_caps;
        return;
    }

    uint8_t mods = keyboard_get_modifiers();
    key_event_t ev = { 0, 0, mods, !released };

    switch (code) {
        case 0x01: ev.keycode = KEY_ESCAPE; break;
        case 0x0E: ev.keycode = KEY_BACKSPACE; ev.ascii = '\b'; break;
        case 0x0F: ev.keycode = KEY_TAB; ev.ascii = '\t'; break;
        case 0x1C: ev.keycode = KEY_ENTER; ev.ascii = '\n'; break;
        case 0x3B: ev.keycode = KEY_F1; break;
        case 0x3C: ev.keycode = KEY_F2; break;
        case 0x3D: ev.keycode = KEY_F3; break;
        case 0x3E: ev.keycode = KEY_F4; break;
        case 0x3F: ev.keycode = KEY_F5; break;
        case 0x40: ev.keycode = KEY_F6; break;
        case 0x41: ev.keycode = KEY_F7; break;
        case 0x42: ev.keycode = KEY_F8; break;
        case 0x43: ev.keycode = KEY_F9; break;
        case 0x44: ev.keycode = KEY_F10; break;
        case 0x57: ev.keycode = KEY_F11; break;
        case 0x58: ev.keycode = KEY_F12; break;
        default: {
            bool shift = (mods & MOD_SHIFT) != 0;
            bool caps  = (mods & MOD_CAPS) != 0;
            char ch = shift ? sc_shift[code] : sc_normal[code];
            if (ch >= 'a' && ch <= 'z' && caps) ch = (char)(ch - 32);
            else if (ch >= 'A' && ch <= 'Z' && caps) ch = (char)(ch + 32);
            if (ch != 0) {
                ev.ascii = ch;
                ev.keycode = (uint16_t)(uint8_t)ch;
            } else {
                return;
            }
            break;
        }
    }
    kbd_push(ev);
}

void ps2_init(void) {
    /* Flush any stale output buffer bytes */
    for (int i = 0; i < 64; i++) {
        if ((inb(PS2_CMD) & 0x01) == 0) break;
        (void)inb(PS2_DATA);
    }

    /* Enable keyboard and mouse interfaces */
    ps2_wait_write();
    outb(PS2_CMD, 0xAE);
    ps2_wait_write();
    outb(PS2_CMD, 0xA8);

    /* Read, update, and write controller configuration byte */
    ps2_wait_write();
    outb(PS2_CMD, 0x20);
    uint8_t cfg = 0x47;
    if (ps2_wait_read()) {
        cfg = inb(PS2_DATA);
    }
    cfg |= 0x03;  /* Enable IRQ1 (keyboard) and IRQ12 (mouse) */
    cfg &= ~0x30; /* Enable clocks for both ports */
    cfg |= 0x40;  /* Keep Scancode Set 1 translation */

    ps2_wait_write();
    outb(PS2_CMD, 0x60);
    ps2_wait_write();
    outb(PS2_DATA, cfg);

    /* Flush any residual data */
    for (int i = 0; i < 32; i++) {
        if ((inb(PS2_CMD) & 0x01) == 0) break;
        (void)inb(PS2_DATA);
    }

    irq_register_handler(1, keyboard_irq_handler);
    pic_unmask(1);
    klog("[PS2] Keyboard initialized (Scancode Set 1, IRQ1)");
}

bool keyboard_poll_event(key_event_t *out) {
    if (!out) return false;
    if (g_kbd_tail == g_kbd_head) return false;
    *out = g_kbd_buf[g_kbd_tail];
    g_kbd_tail = (g_kbd_tail + 1) % KBD_BUF_SIZE;
    return true;
}
