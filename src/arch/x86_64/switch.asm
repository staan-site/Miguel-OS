; Miguel OS x86_64 cooperative task context switch
; void task_switch_asm(uint64_t **old_rsp_ptr, uint64_t *new_rsp);

bits 64
section .text
global task_switch_asm

task_switch_asm:
    push rbx
    push rbp
    push r12
    push r13
    push r14
    push r15

    mov [rdi], rsp
    mov rsp, rsi

    pop r15
    pop r14
    pop r13
    pop r12
    pop rbp
    pop rbx
    ret

section .note.GNU-stack noalloc noexec nowrite progbits
