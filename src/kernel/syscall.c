#include "syscall.h"
#include "serial.h"
#include "pit.h"
#include "pmm.h"
#include "task.h"

void syscall_init(void) {
    klog("[SYSCALL] int 0x80 handler registered (6 syscalls)");
}

void syscall_dispatch(interrupt_frame_t *frame) {
    if (!frame) return;

    switch (frame->rax) {
        case SYS_WRITE: {
            const char *str = (const char *)(uintptr_t)frame->rdi;
            size_t len = (size_t)frame->rsi;
            if (str) {
                for (size_t i = 0; i < len; i++) {
                    serial_putc(str[i]);
                }
                frame->rax = len;
            } else {
                frame->rax = (uint64_t)-1;
            }
            break;
        }
        case SYS_GET_TICKS:
            frame->rax = pit_get_ticks();
            break;
        case SYS_GET_MEMINFO: {
            pmm_stats_t *out = (pmm_stats_t *)(uintptr_t)frame->rdi;
            if (out) {
                pmm_get_stats(out);
                frame->rax = 0;
            } else {
                frame->rax = (uint64_t)-1;
            }
            break;
        }
        case SYS_YIELD:
            task_yield();
            frame->rax = 0;
            break;
        case SYS_GET_PID:
            frame->rax = task_current_pid();
            break;
        case SYS_GET_UPTIME:
            frame->rax = pit_get_uptime_ms();
            break;
        default:
            frame->rax = (uint64_t)-1;
            break;
    }
}
