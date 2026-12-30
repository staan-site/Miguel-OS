#include "idt.h"
#include "gdt.h"
#include "io.h"
#include "pic.h"
#include "serial.h"
#include "syscall.h"
#include "fb.h"
#include "gfx.h"
#include "string.h"

typedef struct PACKED {
    uint16_t offset_low;
    uint16_t selector;
    uint8_t  ist;
    uint8_t  type_attr;
    uint16_t offset_mid;
    uint32_t offset_high;
    uint32_t reserved;
} idt_entry_t;

typedef struct PACKED {
    uint16_t limit;
    uint64_t base;
} idt_ptr_t;

extern uint64_t isr_stub_table[48];
extern uint64_t isr_syscall_stub;

static idt_entry_t idt[256] ALIGNED(16);
static idt_ptr_t idtr;
static irq_handler_t irq_handlers[16];

static const char *const exception_names[32] = {
    "Division By Zero (#DE)",
    "Debug (#DB)",
    "Non-Maskable Interrupt",
    "Breakpoint (#BP)",
    "Overflow (#OF)",
    "Bound Range Exceeded (#BR)",
    "Invalid Opcode (#UD)",
    "Device Not Available (#NM)",
    "Double Fault (#DF)",
    "Coprocessor Segment Overrun",
    "Invalid TSS (#TS)",
    "Segment Not Present (#NP)",
    "Stack-Segment Fault (#SS)",
    "General Protection Fault (#GP)",
    "Page Fault (#PF)",
    "Reserved",
    "x87 Floating-Point (#MF)",
    "Alignment Check (#AC)",
    "Machine Check (#MC)",
    "SIMD Floating-Point (#XM)",
    "Virtualization (#VE)",
    "Control Protection (#CP)",
    "Reserved",
    "Reserved",
    "Reserved",
    "Reserved",
    "Reserved",
    "Reserved",
    "Hypervisor Injection",
    "VMM Communication (#VC)",
    "Security Exception (#SX)",
    "Reserved"
};

static void idt_set_gate(uint8_t vec, uint64_t handler, uint8_t type_attr) {
    idt[vec].offset_low  = (uint16_t)(handler & 0xFFFF);
    idt[vec].selector    = GDT_KERNEL_CODE;
    idt[vec].ist         = 0;
    idt[vec].type_attr   = type_attr;
    idt[vec].offset_mid  = (uint16_t)((handler >> 16) & 0xFFFF);
    idt[vec].offset_high = (uint32_t)((handler >> 32) & 0xFFFFFFFF);
    idt[vec].reserved    = 0;
}

void idt_init(void) {
    memset(idt, 0, sizeof(idt));
    memset(irq_handlers, 0, sizeof(irq_handlers));

    for (uint8_t i = 0; i < 48; i++) {
        idt_set_gate(i, isr_stub_table[i], 0x8E);
    }
    idt_set_gate(0x80, isr_syscall_stub, 0x8E);

    idtr.limit = (uint16_t)(sizeof(idt) - 1);
    idtr.base  = (uint64_t)(uintptr_t)idt;
    __asm__ volatile ("lidt %0" : : "m"(idtr));
}

void irq_register_handler(uint8_t irq, irq_handler_t handler) {
    if (irq < 16) {
        irq_handlers[irq] = handler;
    }
}

static void render_panic_screen(interrupt_frame_t *frame, uint64_t cr2) {
    if (!fb_is_ready()) return;

    int w = (int)fb_width();
    int h = (int)fb_height();
    gfx_reset_clip();
    gfx_fill_gradient_v(0, 0, w, h, 0xFF1A0E16, 0xFF0A060A);
    gfx_fill_rect(0, 0, w, 6, 0xFFE53935);

    const char *name = (frame->int_no < 32) ? exception_names[frame->int_no] : "Unknown Exception";
    char line[128];

    gfx_draw_text(48, 48, "MIGUEL OS  -  KERNEL PANIC", 0xFFFF5252);
    snprintf(line, sizeof(line), "Exception %llu: %s",
             (unsigned long long)frame->int_no, name);
    gfx_draw_text(48, 84, line, 0xFFFFFFFF);

    snprintf(line, sizeof(line), "RIP: 0x%016llx   ERR: 0x%016llx   CR2: 0x%016llx",
             (unsigned long long)frame->rip,
             (unsigned long long)frame->err_code,
             (unsigned long long)cr2);
    gfx_draw_text(48, 128, line, 0xFFFFCCBC);

    snprintf(line, sizeof(line), "RAX: 0x%016llx   RBX: 0x%016llx   RCX: 0x%016llx",
             (unsigned long long)frame->rax,
             (unsigned long long)frame->rbx,
             (unsigned long long)frame->rcx);
    gfx_draw_text(48, 156, line, 0xFFE0E0E0);

    snprintf(line, sizeof(line), "RDX: 0x%016llx   RSI: 0x%016llx   RDI: 0x%016llx",
             (unsigned long long)frame->rdx,
             (unsigned long long)frame->rsi,
             (unsigned long long)frame->rdi);
    gfx_draw_text(48, 176, line, 0xFFE0E0E0);

    snprintf(line, sizeof(line), "RSP: 0x%016llx   RBP: 0x%016llx   FLG: 0x%016llx",
             (unsigned long long)frame->rsp,
             (unsigned long long)frame->rbp,
             (unsigned long long)frame->rflags);
    gfx_draw_text(48, 196, line, 0xFFE0E0E0);

    gfx_draw_text(48, 250, "System halted safely. Please reboot your computer or VM.", 0xFFB0BEC5);
    fb_swap();
}

void interrupt_dispatch(interrupt_frame_t *frame) {
    if (frame->int_no < 32) {
        uint64_t cr2 = read_cr2();
        const char *name = exception_names[frame->int_no];
        klog("[PANIC] EXCEPTION %llu: %s", (unsigned long long)frame->int_no, name);
        klog("[PANIC] RIP=0x%016llx ERR=0x%016llx CR2=0x%016llx CS=0x%llx RFLAGS=0x%016llx",
             (unsigned long long)frame->rip,
             (unsigned long long)frame->err_code,
             (unsigned long long)cr2,
             (unsigned long long)frame->cs,
             (unsigned long long)frame->rflags);
        klog("[PANIC] RAX=0x%016llx RBX=0x%016llx RCX=0x%016llx RDX=0x%016llx",
             (unsigned long long)frame->rax,
             (unsigned long long)frame->rbx,
             (unsigned long long)frame->rcx,
             (unsigned long long)frame->rdx);
        klog("[PANIC] RSI=0x%016llx RDI=0x%016llx RBP=0x%016llx RSP=0x%016llx",
             (unsigned long long)frame->rsi,
             (unsigned long long)frame->rdi,
             (unsigned long long)frame->rbp,
             (unsigned long long)frame->rsp);
        render_panic_screen(frame, cr2);
        for (;;) {
            cli();
            hlt();
        }
    } else if (frame->int_no >= 32 && frame->int_no < 48) {
        uint8_t irq = (uint8_t)(frame->int_no - 32);

        /* Safely handle spurious IRQ7 and IRQ15 */
        if (irq == 7) {
            uint16_t isr = pic_get_isr();
            if (!(isr & (1 << 7))) return;
        } else if (irq == 15) {
            uint16_t isr = pic_get_isr();
            if (!(isr & (1 << 15))) {
                pic_send_eoi(2); /* Still acknowledge master PIC */
                return;
            }
        }

        if (irq_handlers[irq]) {
            irq_handlers[irq](frame);
        }
        pic_send_eoi(irq);
    } else if (frame->int_no == 0x80) {
        syscall_dispatch(frame);
    }
}
