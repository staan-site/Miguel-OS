#include "types.h"
#include "io.h"
#include "multiboot2.h"
#include "gdt.h"
#include "idt.h"
#include "cpuid.h"
#include "serial.h"
#include "pic.h"
#include "pit.h"
#include "rtc.h"
#include "pci.h"
#include "pmm.h"
#include "heap.h"
#include "fb.h"
#include "keyboard.h"
#include "mouse.h"
#include "vfs.h"
#include "unix.h"
#include "net.h"
#include "task.h"
#include "syscall.h"
#include "gfx.h"
#include "desktop.h"
#include "string.h"

static char g_bootloader[64] = "Unknown";
static char g_cmdline[128]   = "";

const char *kernel_get_bootloader(void) {
    return g_bootloader;
}

const char *kernel_get_cmdline(void) {
    return g_cmdline;
}

static void draw_boot_splash(int pct, const char *status) {
    if (!fb_is_ready()) return;

    int w = (int)fb_width();
    int h = (int)fb_height();
    gfx_reset_clip();
    gfx_fill_gradient_v(0, 0, w, h, 0xFF0A1426, 0xFF070C18);

    /* Subtle decorative accent glow bar at top */
    gfx_fill_rect(0, 0, w, 3, 0xFF38BDF8);

    int cx = w / 2;
    int cy = h / 2;
    gfx_draw_miguel_logo(cx - 42, cy - 126, 84);

    const char *title = "MIGUEL OS";
    const char *sub   = "Version 1.0  |  x86_64 Open-Source Operating System";
    gfx_draw_text(cx - (int)strlen(title) * 4, cy - 22, title, 0xFFFFFFFF);
    gfx_draw_text(cx - (int)strlen(sub) * 4, cy + 2, sub, 0xFF7DD3FC);

    int bar_w = 340;
    int bar_h = 10;
    int bar_x = cx - bar_w / 2;
    int bar_y = cy + 44;
    gfx_fill_rounded_rect(bar_x, bar_y, bar_w, bar_h, 5, 0xFF1E293B);
    int fill_w = (bar_w * CLAMP(pct, 0, 100)) / 100;
    if (fill_w > 0) {
        gfx_fill_rounded_rect(bar_x, bar_y, fill_w, bar_h, 5, 0xFF38BDF8);
    }

    if (status) {
        gfx_draw_text(cx - (int)strlen(status) * 4, bar_y + 22, status, 0xFF94A3B8);
    }

    const char *foot = "MiguelKernel 1.0.0  -  Apache License 2.0";
    gfx_draw_text(cx - (int)strlen(foot) * 4, h - 36, foot, 0xFF475569);
    fb_swap();
}

void kernel_main(uint64_t magic, uint64_t mbi_addr) {
    serial_init();
    klog("=====================================================");
    klog("[MIGUEL-OS] MiguelKernel 1.0.0 (x86_64) booting...");
    klog("=====================================================");

    gdt_init();
    idt_init();
    pic_init();
    pit_init(PIT_HZ);
    cpuid_init();

    const cpu_info_t *cpu = cpuid_get_info();
    klog("[CPU] %s (%s) fam=%u mod=%u step=%u",
         cpu->brand, cpu->vendor, cpu->family, cpu->model, cpu->stepping);

    if (magic != MB2_BOOTLOADER_MAGIC) {
        klog("[PANIC] Invalid Multiboot2 magic: 0x%llx", (unsigned long long)magic);
        for (;;) { cli(); hlt(); }
    }

    const mb2_info_t *mbi = (const mb2_info_t *)(uintptr_t)mbi_addr;
    uint64_t mbi_size = mbi->total_size;
    const mb2_tag_mmap_t *mmap_tag = NULL;
    const mb2_tag_framebuffer_t *fb_tag = NULL;

    uint64_t offset = 8;
    while (offset + sizeof(mb2_tag_t) <= mbi_size) {
        const mb2_tag_t *tag = (const mb2_tag_t *)(uintptr_t)(mbi_addr + offset);
        if (tag->type == MB2_TAG_TYPE_END || tag->size < sizeof(mb2_tag_t)) {
            break;
        }
        switch (tag->type) {
            case MB2_TAG_TYPE_BOOT_LOADER_NAME: {
                const mb2_tag_string_t *s = (const mb2_tag_string_t *)tag;
                strncpy(g_bootloader, s->string, sizeof(g_bootloader) - 1);
                break;
            }
            case MB2_TAG_TYPE_CMDLINE: {
                const mb2_tag_string_t *s = (const mb2_tag_string_t *)tag;
                strncpy(g_cmdline, s->string, sizeof(g_cmdline) - 1);
                break;
            }
            case MB2_TAG_TYPE_MMAP:
                mmap_tag = (const mb2_tag_mmap_t *)tag;
                break;
            case MB2_TAG_TYPE_FRAMEBUFFER:
                fb_tag = (const mb2_tag_framebuffer_t *)tag;
                break;
            default:
                break;
        }
        offset += ALIGN_UP((uint64_t)tag->size, 8);
    }

    klog("[BOOT] Bootloader: %s", g_bootloader);

    uint64_t fb_phys = 0;
    uint64_t fb_size = 0;
    if (fb_tag) {
        fb_phys = fb_tag->framebuffer_addr;
        fb_size = (uint64_t)fb_tag->framebuffer_pitch * (uint64_t)fb_tag->framebuffer_height;
    }

    pmm_init(mmap_tag, mbi_addr, mbi_size, fb_phys, fb_size);
    if (!heap_init()) {
        klog("[PANIC] Failed to initialize kernel heap");
        for (;;) { cli(); hlt(); }
    }

    pci_init();

    if (!fb_init(fb_tag)) {
        klog("[PANIC] Framebuffer initialization failed");
        for (;;) { cli(); hlt(); }
    }

    gfx_init();
    draw_boot_splash(20, "Initializing Unix FHS & POSIX Layer...");
    vfs_init();
    unix_init();

    draw_boot_splash(40, "Initializing PS/2 Keyboard & Mouse...");
    ps2_init();
    ps2_mouse_init((int32_t)fb_width(), (int32_t)fb_height());

    draw_boot_splash(60, "Starting Kernel Scheduler & Syscalls...");
    task_init();
    syscall_init();

    draw_boot_splash(78, "Probing Ethernet NIC (e1000 / RTL8139)...");
    sti();
    if (net_init()) {
        draw_boot_splash(88, "Configuring Network (DHCP)...");
        net_dhcp_acquire();
    }

    draw_boot_splash(96, "Launching Miguel Desktop Environment...");

    rtc_time_t now;
    rtc_read(&now);
    klog("[RTC] System time: %04u-%02u-%02u %02u:%02u:%02u",
         now.year, now.month, now.day, now.hour, now.minute, now.second);

    desktop_run();

    for (;;) {
        hlt();
    }
}
