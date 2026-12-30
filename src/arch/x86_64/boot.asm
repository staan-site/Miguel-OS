; Miguel OS x86_64 Multiboot2 Bootstrap
; Enters in 32-bit protected mode from GRUB2, sets up 4 GiB identity mapping
; (2 MiB huge pages), enables PAE + Long Mode + Paging, and calls kernel_main.

MB2_MAGIC       equ 0xE85250D6
MB2_ARCH        equ 0

section .multiboot
align 8
mb2_header_start:
    dd MB2_MAGIC
    dd MB2_ARCH
    dd mb2_header_end - mb2_header_start
    dd (0x100000000 - (MB2_MAGIC + MB2_ARCH + (mb2_header_end - mb2_header_start))) & 0xFFFFFFFF

    ; Framebuffer request tag (type=5, flags=0, size=20, 1024x768x32)
    dw 5
    dw 0
    dd 20
    dd 1024
    dd 768
    dd 32
    dd 0        ; pad to 8-byte alignment before end tag

    ; End tag (type=0, flags=0, size=8)
    dw 0
    dw 0
    dd 8
mb2_header_end:

section .data
align 4
mb2_magic_saved: dd 0
mb2_info_saved:  dd 0

align 16
gdt64:
    dq 0x0000000000000000   ; 0x00 Null
    dq 0x00AF9A000000FFFF   ; 0x08 64-bit Kernel Code
    dq 0x00CF92000000FFFF   ; 0x10 64-bit Kernel Data
gdt64_end:

gdt64_ptr:
    dw gdt64_end - gdt64 - 1
    dd gdt64
    dd 0

section .bss
align 4096
global pml4_table
global pdpt_table
global pd_tables
global pd_fb_table
pml4_table:     resb 4096
pdpt_table:     resb 4096
pd_tables:      resb 4096 * 4   ; 4 PDs = 4 GiB identity map (2 MiB pages)
pd_fb_table:    resb 4096       ; Optional >4 GiB framebuffer PD mapped at 4 GiB virt

align 16
global stack_bottom
global stack_top
stack_bottom:   resb 65536      ; 64 KiB kernel boot stack
stack_top:

section .text
bits 32
global _start
extern kernel_main

_start:
    cli
    mov [mb2_magic_saved], eax
    mov [mb2_info_saved], ebx
    mov esp, stack_top

    ; Zero pml4_table, pdpt_table, pd_fb_table
    cld
    xor eax, eax
    mov edi, pml4_table
    mov ecx, 1024
    rep stosd

    mov edi, pdpt_table
    mov ecx, 1024
    rep stosd

    mov edi, pd_fb_table
    mov ecx, 1024
    rep stosd

    ; PML4[0] -> PDPT (Present | RW)
    mov eax, pdpt_table
    or  eax, 0x03
    mov [pml4_table], eax
    mov dword [pml4_table + 4], 0

    ; PDPT[0..3] -> pd_tables[0..3] (Present | RW)
    xor ecx, ecx
.fill_pdpt:
    mov eax, ecx
    shl eax, 12
    add eax, pd_tables
    or  eax, 0x03
    mov [pdpt_table + ecx * 8], eax
    mov dword [pdpt_table + ecx * 8 + 4], 0
    inc ecx
    cmp ecx, 4
    jl  .fill_pdpt

    ; Fill 2048 PD entries (4 GiB via 2 MiB pages, Present | RW | PS)
    xor ecx, ecx
.fill_pd:
    mov eax, ecx
    shl eax, 21
    or  eax, 0x83
    mov [pd_tables + ecx * 8], eax
    mov dword [pd_tables + ecx * 8 + 4], 0
    inc ecx
    cmp ecx, 2048
    jl  .fill_pd

    ; Load CR3 with PML4
    mov eax, pml4_table
    mov cr3, eax

    ; Enable PAE (CR4 bit 5)
    mov eax, cr4
    or  eax, (1 << 5)
    mov cr4, eax

    ; Enable Long Mode in IA32_EFER MSR (0xC0000080, bit 8)
    mov ecx, 0xC0000080
    rdmsr
    or  eax, (1 << 8)
    wrmsr

    ; Enable Paging (bit 31), Write Protect (bit 16), Protected Mode (bit 0)
    mov eax, cr0
    or  eax, (1 << 31) | (1 << 16) | (1 << 0)
    mov cr0, eax

    ; Load temporary 64-bit GDT and far jump into 64-bit mode
    lgdt [gdt64_ptr]
    jmp 0x08:long_mode_start

bits 64
long_mode_start:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax

    mov rsp, stack_top
    and rsp, -16

    ; Zero-extend 32-bit Multiboot2 args into rdi, rsi
    mov edi, [mb2_magic_saved]
    mov esi, [mb2_info_saved]

    call kernel_main

.hang:
    cli
    hlt
    jmp .hang

section .note.GNU-stack noalloc noexec nowrite progbits
