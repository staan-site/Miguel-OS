#ifndef MIGUEL_MULTIBOOT2_H
#define MIGUEL_MULTIBOOT2_H

#include "types.h"

#define MB2_BOOTLOADER_MAGIC    0x36D76289U

#define MB2_TAG_TYPE_END                0
#define MB2_TAG_TYPE_CMDLINE            1
#define MB2_TAG_TYPE_BOOT_LOADER_NAME   2
#define MB2_TAG_TYPE_BASIC_MEMINFO      4
#define MB2_TAG_TYPE_MMAP               6
#define MB2_TAG_TYPE_FRAMEBUFFER        8
#define MB2_TAG_TYPE_ACPI_OLD           14
#define MB2_TAG_TYPE_ACPI_NEW           15

#define MB2_MMAP_AVAILABLE              1
#define MB2_MMAP_RESERVED               2
#define MB2_MMAP_ACPI_RECLAIMABLE       3
#define MB2_MMAP_NVS                    4
#define MB2_MMAP_BADRAM                 5

#define MB2_FB_TYPE_INDEXED             0
#define MB2_FB_TYPE_RGB                 1
#define MB2_FB_TYPE_EGA_TEXT            2

typedef struct PACKED {
    uint32_t total_size;
    uint32_t reserved;
} mb2_info_t;

typedef struct PACKED {
    uint32_t type;
    uint32_t size;
} mb2_tag_t;

typedef struct PACKED {
    uint32_t type;
    uint32_t size;
    char     string[];
} mb2_tag_string_t;

typedef struct PACKED {
    uint32_t type;
    uint32_t size;
    uint32_t mem_lower;
    uint32_t mem_upper;
} mb2_tag_basic_meminfo_t;

typedef struct PACKED {
    uint64_t addr;
    uint64_t len;
    uint32_t type;
    uint32_t zero;
} mb2_mmap_entry_t;

typedef struct PACKED {
    uint32_t type;
    uint32_t size;
    uint32_t entry_size;
    uint32_t entry_version;
    uint8_t  entries[];
} mb2_tag_mmap_t;

typedef struct PACKED {
    uint32_t type;
    uint32_t size;
    uint64_t framebuffer_addr;
    uint32_t framebuffer_pitch;
    uint32_t framebuffer_width;
    uint32_t framebuffer_height;
    uint8_t  framebuffer_bpp;
    uint8_t  framebuffer_type;
    uint16_t reserved;
    uint8_t  red_field_position;
    uint8_t  red_mask_size;
    uint8_t  green_field_position;
    uint8_t  green_mask_size;
    uint8_t  blue_field_position;
    uint8_t  blue_mask_size;
} mb2_tag_framebuffer_t;

#endif /* MIGUEL_MULTIBOOT2_H */
