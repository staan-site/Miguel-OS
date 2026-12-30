#include "vmm.h"
#include "io.h"
#include "serial.h"

extern uint64_t pdpt_table[512];
extern uint64_t pd_fb_table[512];

#define TWO_MIB         0x200000ULL
#define FOUR_GIB        0x100000000ULL
#define ONE_GIB         0x40000000ULL

void *vmm_map_mmio_2m(uint64_t phys_addr, uint64_t size) {
    if (size == 0) return (void *)(uintptr_t)phys_addr;

    /* Below 4 GiB is already identity-mapped in boot.asm */
    if (phys_addr < FOUR_GIB && phys_addr + size <= FOUR_GIB && phys_addr + size >= phys_addr) {
        return (void *)(uintptr_t)phys_addr;
    }

    uint64_t start  = ALIGN_DOWN(phys_addr, TWO_MIB);
    uint64_t end    = ALIGN_UP(phys_addr + size, TWO_MIB);
    uint64_t span   = end - start;
    if (span > ONE_GIB) {
        klog("[VMM] Error: MMIO span %llu bytes exceeds 1 GiB window", (unsigned long long)span);
        return NULL;
    }

    uint64_t pages = span / TWO_MIB;
    for (uint64_t i = 0; i < pages; i++) {
        uint64_t p = start + i * TWO_MIB;
        /* Present (1) | RW (2) | PCD (16) | PS=2MiB (128) = 0x93 */
        pd_fb_table[i] = p | 0x93ULL;
    }

    /* Map PDPT[4] -> virtual base 4 GiB */
    pdpt_table[4] = (uint64_t)(uintptr_t)pd_fb_table | 0x03ULL;
    write_cr3(read_cr3());

    uint64_t virt = FOUR_GIB + (phys_addr - start);
    klog("[VMM] Mapped high MMIO phys=0x%llx size=%llu -> virt=0x%llx (%llu x 2 MiB)",
         (unsigned long long)phys_addr,
         (unsigned long long)size,
         (unsigned long long)virt,
         (unsigned long long)pages);
    return (void *)(uintptr_t)virt;
}
