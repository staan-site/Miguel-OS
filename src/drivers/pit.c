#include "pit.h"
#include "io.h"
#include "idt.h"
#include "pic.h"

#define PIT_BASE_FREQ 1193182U
#define PIT_CH0_DATA  0x40
#define PIT_CMD       0x43

static volatile uint64_t g_ticks = 0;
static uint32_t g_hz = PIT_HZ;

static void pit_irq_handler(interrupt_frame_t *frame) {
    UNUSED(frame);
    g_ticks++;
}

void pit_init(uint32_t hz) {
    if (hz == 0) hz = PIT_HZ;
    g_hz = hz;
    uint32_t divisor = PIT_BASE_FREQ / hz;
    if (divisor > 65535U) divisor = 65535U;
    if (divisor < 1U) divisor = 1U;

    outb(PIT_CMD, 0x36); /* Channel 0, lo/hi byte, mode 3 (square wave) */
    outb(PIT_CH0_DATA, (uint8_t)(divisor & 0xFF));
    outb(PIT_CH0_DATA, (uint8_t)((divisor >> 8) & 0xFF));

    irq_register_handler(0, pit_irq_handler);
    pic_unmask(0);
}

uint64_t pit_get_ticks(void) {
    return g_ticks;
}

uint64_t pit_get_uptime_ms(void) {
    return (g_ticks * 1000ULL) / (uint64_t)g_hz;
}

void pit_sleep_ms(uint32_t ms) {
    uint64_t wait_ticks = ((uint64_t)ms * (uint64_t)g_hz + 999ULL) / 1000ULL;
    if (wait_ticks == 0) wait_ticks = 1;
    uint64_t target = g_ticks + wait_ticks;
    while (g_ticks < target) {
        hlt();
    }
}
