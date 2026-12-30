#ifndef MIGUEL_VMM_H
#define MIGUEL_VMM_H

#include "types.h"

void *vmm_map_mmio_2m(uint64_t phys_addr, uint64_t size);

#endif /* MIGUEL_VMM_H */
