#ifndef MIGUEL_SYSCALL_H
#define MIGUEL_SYSCALL_H

#include "idt.h"

#define SYS_WRITE       1
#define SYS_GET_TICKS   2
#define SYS_GET_MEMINFO 3
#define SYS_YIELD       4
#define SYS_GET_PID     5
#define SYS_GET_UPTIME  6

void syscall_init(void);
void syscall_dispatch(interrupt_frame_t *frame);

#endif /* MIGUEL_SYSCALL_H */
