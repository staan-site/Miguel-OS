#include "elf.h"
#include "string.h"

bool elf_inspect(const uint8_t *data, size_t len, elf_info_t *out) {
    if (!data || len < sizeof(Elf64_Ehdr)) return false;
    const Elf64_Ehdr *eh = (const Elf64_Ehdr *)data;
    if (eh->e_ident[0] != ELF_MAGIC0 || eh->e_ident[1] != ELF_MAGIC1 ||
        eh->e_ident[2] != ELF_MAGIC2 || eh->e_ident[3] != ELF_MAGIC3) {
        return false;
    }
    if (out) {
        memset(out, 0, sizeof(*out));
        out->valid     = true;
        out->elf_class = eh->e_ident[4];
        out->type      = eh->e_type;
        out->machine   = eh->e_machine;
        out->entry     = eh->e_entry;
        out->phnum     = eh->e_phnum;
    }
    return true;
}

bool elf_is_script(const uint8_t *data, size_t len) {
    return (data && len >= 2 && data[0] == '#' && data[1] == '!');
}
