#include "syscall.h"
#include "unix.h"
#include "serial.h"
#include "pit.h"
#include "pmm.h"
#include "task.h"
#include "string.h"

void syscall_init(void) {
    klog("[SYSCALL] int 0x80 handler registered (POSIX + Miguel OS syscalls)");
}

void syscall_dispatch(interrupt_frame_t *frame) {
    if (!frame) return;

    switch (frame->rax) {
        case SYS_READ:
            frame->rax = (uint64_t)unix_read((int)frame->rdi, (void *)(uintptr_t)frame->rsi, (size_t)frame->rdx);
            break;
        case SYS_WRITE:
            frame->rax = (uint64_t)unix_write((int)frame->rdi, (const void *)(uintptr_t)frame->rsi, (size_t)frame->rdx);
            break;
        case SYS_OPEN:
            frame->rax = (uint64_t)(int64_t)unix_open((const char *)(uintptr_t)frame->rdi,
                                                       (int)frame->rsi, (uint32_t)frame->rdx);
            break;
        case SYS_CLOSE:
            frame->rax = (uint64_t)(int64_t)unix_close((int)frame->rdi);
            break;
        case SYS_STAT:
            frame->rax = (uint64_t)(int64_t)unix_stat((const char *)(uintptr_t)frame->rdi,
                                                       (struct unix_stat *)(uintptr_t)frame->rsi);
            break;
        case SYS_LSEEK:
            frame->rax = (uint64_t)unix_lseek((int)frame->rdi, (int64_t)frame->rsi, (int)frame->rdx);
            break;
        case SYS_PIPE:
            frame->rax = (uint64_t)(int64_t)unix_pipe((int *)(uintptr_t)frame->rdi);
            break;
        case SYS_DUP2:
            frame->rax = (uint64_t)(int64_t)unix_dup2((int)frame->rdi, (int)frame->rsi);
            break;
        case SYS_GETPID:
            frame->rax = task_current_pid();
            break;
        case SYS_SOCKET:
            frame->rax = (uint64_t)(int64_t)unix_socket((int)frame->rdi, (int)frame->rsi, (int)frame->rdx);
            break;
        case SYS_CONNECT:
            frame->rax = (uint64_t)(int64_t)unix_connect((int)frame->rdi,
                                                          (const struct unix_sockaddr_in *)(uintptr_t)frame->rsi);
            break;
        case SYS_SEND:
            frame->rax = (uint64_t)unix_send((int)frame->rdi, (const void *)(uintptr_t)frame->rsi, (size_t)frame->rdx);
            break;
        case SYS_RECV:
            frame->rax = (uint64_t)unix_recv((int)frame->rdi, (void *)(uintptr_t)frame->rsi, (size_t)frame->rdx);
            break;
        case SYS_UNAME:
            frame->rax = (uint64_t)(int64_t)unix_uname((struct unix_utsname *)(uintptr_t)frame->rdi);
            break;
        case SYS_GETCWD: {
            char *buf = (char *)(uintptr_t)frame->rdi;
            size_t sz = (size_t)frame->rsi;
            const char *pwd = unix_getenv("PWD");
            if (!pwd) pwd = "/";
            if (buf && sz > strlen(pwd)) {
                strcpy(buf, pwd);
                frame->rax = (uint64_t)(uintptr_t)buf;
            } else {
                frame->rax = 0;
            }
            break;
        }
        case SYS_CHDIR: {
            const char *path = (const char *)(uintptr_t)frame->rdi;
            if (path && vfs_resolve(path) && vfs_resolve(path)->is_dir) {
                unix_setenv("PWD", path);
                frame->rax = 0;
            } else {
                frame->rax = (uint64_t)(int64_t)-ENOENT;
            }
            break;
        }
        case SYS_MKDIR:
            frame->rax = (uint64_t)(int64_t)unix_mkdir((const char *)(uintptr_t)frame->rdi, (uint32_t)frame->rsi);
            break;
        case SYS_UNLINK:
            frame->rax = (uint64_t)(int64_t)unix_unlink((const char *)(uintptr_t)frame->rdi);
            break;
        case SYS_CHMOD:
            frame->rax = (uint64_t)(int64_t)unix_chmod((const char *)(uintptr_t)frame->rdi, (uint32_t)frame->rsi);
            break;
        case SYS_GETUID:
        case SYS_GETGID:
            frame->rax = 1000;
            break;
        case SYS_TIME:
            frame->rax = (uint64_t)unix_time();
            break;
        case SYS_GET_TICKS:
            frame->rax = pit_get_ticks();
            break;
        case SYS_GET_MEMINFO: {
            pmm_stats_t *out = (pmm_stats_t *)(uintptr_t)frame->rdi;
            if (out) { pmm_get_stats(out); frame->rax = 0; }
            else frame->rax = (uint64_t)-1;
            break;
        }
        case SYS_YIELD:
            task_yield();
            frame->rax = 0;
            break;
        case SYS_GET_UPTIME:
            frame->rax = pit_get_uptime_ms();
            break;
        default:
            frame->rax = (uint64_t)(int64_t)-ENOSYS;
            break;
    }
}
