#ifndef MIGUEL_PMM_H
#define MIGUEL_PMM_H

#include "types.h"
#include "multiboot2.h"

#define PAGE_SIZE 4096ULL

typedef struct {
    uint64_t total_bytes;
    uint64_t used_bytes;
    uint64_t free_bytes;
    uint64_t detected_bytes;
    uint64_t total_frames;
    uint64_t free_frames;
} pmm_stats_t;

void     pmm_init(const mb2_tag_mmap_t *mmap, uint64_t mbi_addr, uint64_t mbi_size,
                  uint64_t fb_addr, uint64_t fb_size);
uint64_t pmm_alloc_frame(void);
uint64_t pmm_alloc_contiguous(size_t count);
void     pmm_free_frame(uint64_t phys_addr);
void     pmm_free_contiguous(uint64_t phys_addr, size_t count);
void     pmm_get_stats(pmm_stats_t *out);

#endif /* MIGUEL_PMM_H */
