#include "gdt.h"
#include "string.h"

typedef struct PACKED {
    uint16_t limit_low;
    uint16_t base_low;
    uint8_t  base_mid;
    uint8_t  access;
    uint8_t  granularity;
    uint8_t  base_high;
} gdt_entry_t;

typedef struct PACKED {
    uint16_t limit_low;
    uint16_t base_low;
    uint8_t  base_mid;
    uint8_t  access;
    uint8_t  granularity;
    uint8_t  base_high;
    uint32_t base_upper;
    uint32_t reserved;
} gdt_tss_entry_t;

typedef struct PACKED {
    uint16_t limit;
    uint64_t base;
} gdt_ptr_t;

typedef struct PACKED {
    gdt_entry_t     null;
    gdt_entry_t     kernel_code;
    gdt_entry_t     kernel_data;
    gdt_entry_t     user_data;
    gdt_entry_t     user_code;
    gdt_tss_entry_t tss;
} gdt_table_t;

extern void gdt_flush(uint64_t gdtr_ptr);
extern void tss_flush(uint16_t sel);
extern uint8_t stack_top[];

static gdt_table_t gdt ALIGNED(16);
static tss_t tss ALIGNED(16);
static gdt_ptr_t gdtr;

static void set_gdt_entry(gdt_entry_t *e, uint32_t base, uint32_t limit,
                          uint8_t access, uint8_t gran) {
    e->limit_low   = (uint16_t)(limit & 0xFFFF);
    e->base_low    = (uint16_t)(base & 0xFFFF);
    e->base_mid    = (uint8_t)((base >> 16) & 0xFF);
    e->access      = access;
    e->granularity = (uint8_t)(((limit >> 16) & 0x0F) | (gran & 0xF0));
    e->base_high   = (uint8_t)((base >> 24) & 0xFF);
}

static void set_tss_entry(gdt_tss_entry_t *e, uint64_t base, uint32_t limit) {
    e->limit_low   = (uint16_t)(limit & 0xFFFF);
    e->base_low    = (uint16_t)(base & 0xFFFF);
    e->base_mid    = (uint8_t)((base >> 16) & 0xFF);
    e->access      = 0x89; /* Present, Ring 0, 64-bit TSS Available */
    e->granularity = (uint8_t)((limit >> 16) & 0x0F);
    e->base_high   = (uint8_t)((base >> 24) & 0xFF);
    e->base_upper  = (uint32_t)((base >> 32) & 0xFFFFFFFF);
    e->reserved    = 0;
}

void gdt_init(void) {
    memset(&gdt, 0, sizeof(gdt));
    memset(&tss, 0, sizeof(tss));

    set_gdt_entry(&gdt.null,        0, 0,          0x00, 0x00);
    set_gdt_entry(&gdt.kernel_code, 0, 0xFFFFF,    0x9A, 0xA0); /* L=1, G=1 */
    set_gdt_entry(&gdt.kernel_data, 0, 0xFFFFF,    0x92, 0xC0);
    set_gdt_entry(&gdt.user_data,   0, 0xFFFFF,    0xF2, 0xC0);
    set_gdt_entry(&gdt.user_code,   0, 0xFFFFF,    0xFA, 0xA0);

    tss.rsp0 = (uint64_t)(uintptr_t)stack_top;
    tss.iomap_base = (uint16_t)sizeof(tss_t);
    set_tss_entry(&gdt.tss, (uint64_t)(uintptr_t)&tss, (uint32_t)(sizeof(tss_t) - 1));

    gdtr.limit = (uint16_t)(sizeof(gdt_table_t) - 1);
    gdtr.base  = (uint64_t)(uintptr_t)&gdt;

    gdt_flush((uint64_t)(uintptr_t)&gdtr);
    tss_flush(GDT_TSS);
}

void tss_set_rsp0(uint64_t rsp0) {
    tss.rsp0 = rsp0;
}
