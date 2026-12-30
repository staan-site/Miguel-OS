#include "vmm.h"
#include "io.h"
#include "serial.h"

extern uint64_t pdpt_table[512];
extern uint64_t pd_fb_table[512];

#define TWO_MIB         0x200000ULL
#define FOUR_GIB        0x100000000ULL
#define MAX_MMIO_SLOTS  512ULL

static uint64_t g_mmio_next_slot = 0;

void *vmm_map_mmio_2m(uint64_t phys_addr, uint64_t size) {
    if (size == 0) return (void *)(uintptr_t)phys_addr;

    /* Below 4 GiB is already identity-mapped in boot.asm */
    if (phys_addr < FOUR_GIB && phys_addr + size <= FOUR_GIB && phys_addr + size >= phys_addr) {
        return (void *)(uintptr_t)phys_addr;
    }

    uint64_t start  = ALIGN_DOWN(phys_addr, TWO_MIB);
    uint64_t end    = ALIGN_UP(phys_addr + size, TWO_MIB);
    uint64_t span   = end - start;
    uint64_t pages  = span / TWO_MIB;

    if (g_mmio_next_slot + pages > MAX_MMIO_SLOTS) {
        klog("[VMM] Error: out of high MMIO slots (need %llu, used %llu/512)",
             (unsigned long long)pages, (unsigned long long)g_mmio_next_slot);
        return NULL;
    }

    uint64_t base_slot = g_mmio_next_slot;
    for (uint64_t i = 0; i < pages; i++) {
        uint64_t p = start + i * TWO_MIB;
        /* Present (1) | RW (2) | PCD (16) | PS=2MiB (128) = 0x93 */
        pd_fb_table[base_slot + i] = p | 0x93ULL;
    }
    g_mmio_next_slot += pages;

    /* Map PDPT[4] -> virtual base 4 GiB */
    pdpt_table[4] = (uint64_t)(uintptr_t)pd_fb_table | 0x03ULL;
    write_cr3(read_cr3());

    uint64_t virt = FOUR_GIB + base_slot * TWO_MIB + (phys_addr - start);
    klog("[VMM] Mapped high MMIO phys=0x%llx size=%llu -> virt=0x%llx (slots %llu..%llu)",
         (unsigned long long)phys_addr,
         (unsigned long long)size,
         (unsigned long long)virt,
         (unsigned long long)base_slot,
         (unsigned long long)(base_slot + pages - 1));
    return (void *)(uintptr_t)virt;
}
