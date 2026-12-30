#ifndef MIGUEL_CPUID_H
#define MIGUEL_CPUID_H

#include "types.h"

typedef struct {
    char     vendor[16];
    char     brand[52];
    uint32_t max_basic_leaf;
    uint32_t max_ext_leaf;
    uint32_t family;
    uint32_t model;
    uint32_t stepping;
    uint32_t feat_ecx;
    uint32_t feat_edx;
    bool     has_sse;
    bool     has_sse2;
    bool     has_apic;
    bool     has_tsc;
    bool     has_fpu;
    bool     has_msr;
    bool     has_pae;
    bool     has_avx;
} cpu_info_t;

void cpuid_init(void);
const cpu_info_t *cpuid_get_info(void);

#endif /* MIGUEL_CPUID_H */
