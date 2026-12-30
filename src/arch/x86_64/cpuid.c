#include "cpuid.h"
#include "string.h"

static cpu_info_t g_cpu;

static inline void cpuid(uint32_t leaf, uint32_t subleaf,
                         uint32_t *eax, uint32_t *ebx,
                         uint32_t *ecx, uint32_t *edx) {
    __asm__ volatile (
        "cpuid"
        : "=a"(*eax), "=b"(*ebx), "=c"(*ecx), "=d"(*edx)
        : "a"(leaf), "c"(subleaf)
    );
}

void cpuid_init(void) {
    memset(&g_cpu, 0, sizeof(g_cpu));

    uint32_t eax, ebx, ecx, edx;
    cpuid(0, 0, &eax, &ebx, &ecx, &edx);
    g_cpu.max_basic_leaf = eax;
    memcpy(g_cpu.vendor + 0, &ebx, 4);
    memcpy(g_cpu.vendor + 4, &edx, 4);
    memcpy(g_cpu.vendor + 8, &ecx, 4);
    g_cpu.vendor[12] = '\0';

    if (g_cpu.max_basic_leaf >= 1) {
        cpuid(1, 0, &eax, &ebx, &ecx, &edx);
        uint32_t base_family = (eax >> 8) & 0xF;
        uint32_t base_model  = (eax >> 4) & 0xF;
        uint32_t ext_family  = (eax >> 20) & 0xFF;
        uint32_t ext_model   = (eax >> 16) & 0xF;
        g_cpu.stepping = eax & 0xF;
        g_cpu.family   = (base_family == 0xF) ? (base_family + ext_family) : base_family;
        g_cpu.model    = (base_family == 0x6 || base_family == 0xF)
                         ? ((ext_model << 4) | base_model) : base_model;
        g_cpu.feat_ecx = ecx;
        g_cpu.feat_edx = edx;
        g_cpu.has_fpu  = (edx & (1u << 0)) != 0;
        g_cpu.has_tsc  = (edx & (1 << 4)) != 0;
        g_cpu.has_msr  = (edx & (1 << 5)) != 0;
        g_cpu.has_pae  = (edx & (1 << 6)) != 0;
        g_cpu.has_apic = (edx & (1 << 9)) != 0;
        g_cpu.has_sse  = (edx & (1 << 25)) != 0;
        g_cpu.has_sse2 = (edx & (1 << 26)) != 0;
        g_cpu.has_avx  = (ecx & (1 << 28)) != 0;
    }

    cpuid(0x80000000, 0, &eax, &ebx, &ecx, &edx);
    g_cpu.max_ext_leaf = eax;

    if (g_cpu.max_ext_leaf >= 0x80000004) {
        char raw[52];
        memset(raw, 0, sizeof(raw));
        for (uint32_t i = 0; i < 3; i++) {
            cpuid(0x80000002 + i, 0, &eax, &ebx, &ecx, &edx);
            memcpy(raw + i * 16 + 0,  &eax, 4);
            memcpy(raw + i * 16 + 4,  &ebx, 4);
            memcpy(raw + i * 16 + 8,  &ecx, 4);
            memcpy(raw + i * 16 + 12, &edx, 4);
        }
        const char *trim = raw;
        while (*trim == ' ') trim++;
        strncpy(g_cpu.brand, trim, sizeof(g_cpu.brand) - 1);
    } else {
        snprintf(g_cpu.brand, sizeof(g_cpu.brand), "%s x86_64 Processor", g_cpu.vendor);
    }
}

const cpu_info_t *cpuid_get_info(void) {
    return &g_cpu;
}
