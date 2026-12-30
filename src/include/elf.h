#ifndef MIGUEL_ELF_H
#define MIGUEL_ELF_H

#include "types.h"

#define ELF_MAGIC0 0x7F
#define ELF_MAGIC1 'E'
#define ELF_MAGIC2 'L'
#define ELF_MAGIC3 'F'

#define ELFCLASS64 2
#define EM_X86_64  62

typedef struct PACKED {
    uint8_t  e_ident[16];
    uint16_t e_type;
    uint16_t e_machine;
    uint32_t e_version;
    uint64_t e_entry;
    uint64_t e_phoff;
    uint64_t e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize;
    uint16_t e_phentsize;
    uint16_t e_phnum;
    uint16_t e_shentsize;
    uint16_t e_shnum;
    uint16_t e_shstrndx;
} Elf64_Ehdr;

typedef struct PACKED {
    uint32_t p_type;
    uint32_t p_flags;
    uint64_t p_offset;
    uint64_t p_vaddr;
    uint64_t p_paddr;
    uint64_t p_filesz;
    uint64_t p_memsz;
    uint64_t p_align;
} Elf64_Phdr;

typedef struct {
    bool     valid;
    uint8_t  elf_class;
    uint16_t type;
    uint16_t machine;
    uint64_t entry;
    uint16_t phnum;
} elf_info_t;

bool elf_inspect(const uint8_t *data, size_t len, elf_info_t *out);
bool elf_is_script(const uint8_t *data, size_t len);

#endif /* MIGUEL_ELF_H */
