#ifndef MIGUEL_SYSCALL_H
#define MIGUEL_SYSCALL_H

#include "idt.h"

/* POSIX-numbered x86_64 syscalls via int 0x80 */
#define SYS_READ        0
#define SYS_WRITE       1
#define SYS_OPEN        2
#define SYS_CLOSE       3
#define SYS_STAT        4
#define SYS_LSEEK       8
#define SYS_PIPE        22
#define SYS_DUP2        33
#define SYS_GETPID      39
#define SYS_SOCKET      41
#define SYS_CONNECT     42
#define SYS_SEND        44
#define SYS_RECV        45
#define SYS_UNAME       63
#define SYS_GETCWD      79
#define SYS_CHDIR       80
#define SYS_MKDIR       83
#define SYS_UNLINK      87
#define SYS_CHMOD       90
#define SYS_GETUID      102
#define SYS_GETGID      104
#define SYS_TIME        201

/* Miguel OS extension syscalls */
#define SYS_GET_TICKS   300
#define SYS_GET_MEMINFO 301
#define SYS_YIELD       302
#define SYS_GET_UPTIME  303

void syscall_init(void);
void syscall_dispatch(interrupt_frame_t *frame);

#endif /* MIGUEL_SYSCALL_H */
