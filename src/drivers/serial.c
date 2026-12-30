#include <stdarg.h>
#include "serial.h"
#include "io.h"
#include "string.h"

#define COM1_PORT 0x3F8

static bool g_serial_ready = false;

void serial_init(void) {
    outb(COM1_PORT + 1, 0x00); /* Disable interrupts */
    outb(COM1_PORT + 3, 0x80); /* Enable DLAB */
    outb(COM1_PORT + 0, 0x01); /* Divisor low  (115200 baud) */
    outb(COM1_PORT + 1, 0x00); /* Divisor high */
    outb(COM1_PORT + 3, 0x03); /* 8 bits, no parity, 1 stop bit */
    outb(COM1_PORT + 2, 0xC7); /* Enable FIFO, clear, 14-byte threshold */
    outb(COM1_PORT + 4, 0x0B); /* IRQs enabled, RTS/DSR set */
    g_serial_ready = true;
}

void serial_putc(char c) {
    if (!g_serial_ready) return;
    if (c == '\n') {
        for (int i = 0; i < 10000; i++) {
            if (inb(COM1_PORT + 5) & 0x20) break;
        }
        outb(COM1_PORT, '\r');
    }
    for (int i = 0; i < 10000; i++) {
        if (inb(COM1_PORT + 5) & 0x20) break;
    }
    outb(COM1_PORT, (uint8_t)c);
}

void serial_puts(const char *s) {
    if (!s) return;
    while (*s) {
        serial_putc(*s++);
    }
}

void klog(const char *fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    serial_puts(buf);
    serial_putc('\n');
}
