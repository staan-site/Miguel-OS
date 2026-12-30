#include "power.h"
#include "io.h"
#include "serial.h"
#include "fb.h"
#include "gfx.h"
#include "string.h"

void power_reboot(void) {
    klog("[POWER] Reboot requested");
    cli();

    /* Flush PS/2 controller input buffer briefly, then pulse CPU reset */
    for (int i = 0; i < 10000; i++) {
        if ((inb(0x64) & 0x02) == 0) break;
        io_wait();
    }
    outb(0x64, 0xFE);
    for (int i = 0; i < 50000; i++) io_wait();

    /* ACPI/PCI CF9 reset fallback */
    outb(0xCF9, 0x06);
    for (int i = 0; i < 50000; i++) io_wait();

    /* Final halt fallback */
    for (;;) {
        cli();
        hlt();
    }
}

void power_shutdown(void) {
    klog("[POWER] Shutdown requested");
    cli();

    /* QEMU / Bochs ACPI power-off */
    outw(0x604, 0x2000);
    /* VirtualBox ACPI power-off */
    outw(0x4004, 0x3400);
    /* Legacy QEMU / Bochs */
    outw(0xB004, 0x2000);

    /* If running on real hardware without AML S5 parser, show safe halt screen */
    if (fb_is_ready()) {
        int w = (int)fb_width();
        int h = (int)fb_height();
        gfx_reset_clip();
        gfx_fill_gradient_v(0, 0, w, h, 0xFF0A1426, 0xFF05080F);
        gfx_draw_miguel_logo(w / 2 - 36, h / 2 - 110, 72);
        const char *msg1 = "Miguel OS has shut down safely.";
        const char *msg2 = "You may now power off your computer or close this VM.";
        gfx_draw_text(w / 2 - (int)strlen(msg1) * 4, h / 2 - 12, msg1, 0xFFFFFFFF);
        gfx_draw_text(w / 2 - (int)strlen(msg2) * 4, h / 2 + 16, msg2, 0xFF90A4AE);
        fb_swap();
    }

    for (;;) {
        cli();
        hlt();
    }
}
