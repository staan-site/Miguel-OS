#include "pmm.h"
#include "string.h"
#include "serial.h"

#define PMM_MAX_FRAMES  (1024ULL * 1024ULL) /* 4 GiB / 4 KiB */
#define PMM_MAX_BYTES   (PMM_MAX_FRAMES * PAGE_SIZE)
#define PMM_WORDS       (PMM_MAX_FRAMES / 32ULL)

extern uint8_t _kernel_start[];
extern uint8_t _kernel_end[];

static uint32_t pmm_bitmap[PMM_WORDS];
static uint64_t g_total_frames = 0;
static uint64_t g_free_frames  = 0;
static uint64_t g_detected_bytes = 0;
static uint64_t g_last_alloc = 256; /* Skip first 1 MiB */

static inline bool bitmap_test(uint64_t frame) {
    return (pmm_bitmap[frame >> 5] & (1U << (frame & 31))) != 0;
}

static inline void bitmap_set(uint64_t frame) {
    pmm_bitmap[frame >> 5] |= (1U << (frame & 31));
}

static inline void bitmap_clear(uint64_t frame) {
    pmm_bitmap[frame >> 5] &= ~(1U << (frame & 31));
}

static void reserve_range(uint64_t start, uint64_t end) {
    if (start >= PMM_MAX_BYTES) return;
    if (end > PMM_MAX_BYTES) end = PMM_MAX_BYTES;
    if (end <= start) return;

    uint64_t f_start = ALIGN_DOWN(start, PAGE_SIZE) / PAGE_SIZE;
    uint64_t f_end   = ALIGN_UP(end, PAGE_SIZE) / PAGE_SIZE;
    if (f_end > PMM_MAX_FRAMES) f_end = PMM_MAX_FRAMES;

    for (uint64_t f = f_start; f < f_end; f++) {
        if (!bitmap_test(f)) {
            bitmap_set(f);
            if (g_free_frames > 0) g_free_frames--;
        }
    }
}

void pmm_init(const mb2_tag_mmap_t *mmap, uint64_t mbi_addr, uint64_t mbi_size,
              uint64_t fb_addr, uint64_t fb_size) {
    memset(pmm_bitmap, 0xFF, sizeof(pmm_bitmap));
    g_total_frames = 0;
    g_free_frames = 0;
    g_detected_bytes = 0;
    g_last_alloc = 256;

    if (mmap && mmap->entry_size >= sizeof(mb2_mmap_entry_t)) {
        uint64_t entries_bytes = mmap->size - sizeof(mb2_tag_mmap_t);
        uint64_t count = entries_bytes / mmap->entry_size;
        for (uint64_t i = 0; i < count; i++) {
            const mb2_mmap_entry_t *e = (const mb2_mmap_entry_t *)(mmap->entries + i * mmap->entry_size);
            if (e->type != MB2_MMAP_AVAILABLE) continue;

            g_detected_bytes += e->len;
            uint64_t start = e->addr;
            uint64_t end   = e->addr + e->len;
            if (end < start) end = PMM_MAX_BYTES;
            if (start < 0x100000ULL) start = 0x100000ULL;
            if (end > PMM_MAX_BYTES) end = PMM_MAX_BYTES;
            if (end <= start) continue;

            uint64_t f_start = ALIGN_UP(start, PAGE_SIZE) / PAGE_SIZE;
            uint64_t f_end   = ALIGN_DOWN(end, PAGE_SIZE) / PAGE_SIZE;
            for (uint64_t f = f_start; f < f_end; f++) {
                if (bitmap_test(f)) {
                    bitmap_clear(f);
                    g_free_frames++;
                    g_total_frames++;
                }
            }
        }
    } else {
        /* Safe fallback if no mmap tag (assume 64 MiB above 1 MiB) */
        g_detected_bytes = 64ULL * 1024ULL * 1024ULL;
        uint64_t f_start = 0x100000ULL / PAGE_SIZE;
        uint64_t f_end   = (64ULL * 1024ULL * 1024ULL) / PAGE_SIZE;
        for (uint64_t f = f_start; f < f_end; f++) {
            bitmap_clear(f);
            g_free_frames++;
            g_total_frames++;
        }
    }

    /* Re-reserve low memory + kernel image, Multiboot2 info, and low framebuffer */
    uint64_t k_end = (uint64_t)(uintptr_t)_kernel_end;
    reserve_range(0, k_end);
    if (mbi_addr != 0 && mbi_size != 0) {
        reserve_range(mbi_addr, mbi_addr + mbi_size);
    }
    if (fb_addr != 0 && fb_size != 0 && fb_addr < PMM_MAX_BYTES) {
        reserve_range(fb_addr, fb_addr + fb_size);
    }

    klog("[MM] PMM initialized: detected=%llu MiB usable=%llu MiB free=%llu MiB kernel_end=0x%llx",
         (unsigned long long)(g_detected_bytes / (1024ULL * 1024ULL)),
         (unsigned long long)((g_total_frames * PAGE_SIZE) / (1024ULL * 1024ULL)),
         (unsigned long long)((g_free_frames * PAGE_SIZE) / (1024ULL * 1024ULL)),
         (unsigned long long)k_end);
}

uint64_t pmm_alloc_frame(void) {
    return pmm_alloc_contiguous(1);
}

uint64_t pmm_alloc_contiguous(size_t count) {
    if (count == 0 || count > g_free_frames) return 0;

    for (int pass = 0; pass < 2; pass++) {
        uint64_t start = (pass == 0) ? g_last_alloc : 256;
        uint64_t limit = (pass == 0) ? PMM_MAX_FRAMES : g_last_alloc;
        uint64_t run = 0;
        uint64_t run_start = start;

        for (uint64_t f = start; f < limit; f++) {
            if (!bitmap_test(f)) {
                if (run == 0) run_start = f;
                run++;
                if (run == count) {
                    for (uint64_t k = 0; k < count; k++) {
                        bitmap_set(run_start + k);
                    }
                    g_free_frames -= count;
                    g_last_alloc = run_start + count;
                    return run_start * PAGE_SIZE;
                }
            } else {
                run = 0;
                /* Fast-skip fully occupied 32-frame words */
                if ((f & 31) == 0 && pmm_bitmap[f >> 5] == 0xFFFFFFFFU) {
                    f += 31;
                }
            }
        }
    }
    return 0;
}

void pmm_free_frame(uint64_t phys_addr) {
    pmm_free_contiguous(phys_addr, 1);
}

void pmm_free_contiguous(uint64_t phys_addr, size_t count) {
    if (phys_addr < 0x100000ULL) return;
    uint64_t f_start = phys_addr / PAGE_SIZE;
    for (size_t i = 0; i < count; i++) {
        uint64_t f = f_start + i;
        if (f >= PMM_MAX_FRAMES) break;
        if (bitmap_test(f)) {
            bitmap_clear(f);
            g_free_frames++;
        }
    }
    if (f_start < g_last_alloc) g_last_alloc = f_start;
}

void pmm_get_stats(pmm_stats_t *out) {
    if (!out) return;
    out->total_frames   = g_total_frames;
    out->free_frames    = g_free_frames;
    out->total_bytes    = g_total_frames * PAGE_SIZE;
    out->free_bytes     = g_free_frames * PAGE_SIZE;
    out->used_bytes     = (g_total_frames >= g_free_frames)
                          ? (g_total_frames - g_free_frames) * PAGE_SIZE : 0;
    out->detected_bytes = g_detected_bytes;
}
