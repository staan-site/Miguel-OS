#include "unix.h"
#include "syscall.h"
#include "net.h"
#include "heap.h"
#include "rtc.h"
#include "serial.h"
#include "string.h"

#define PIPE_BUF_SZ 8192

typedef enum {
    FD_NONE = 0,
    FD_CONSOLE,
    FD_VFS,
    FD_PIPE_READ,
    FD_PIPE_WRITE,
    FD_TCP_SOCK,
    FD_UDP_SOCK
} fd_kind_t;

typedef struct {
    uint8_t data[PIPE_BUF_SZ];
    size_t  head;
    size_t  tail;
    size_t  count;
    int     readers;
    int     writers;
} unix_pipe_t;

typedef struct {
    fd_kind_t    kind;
    char         path[VFS_PATH_MAX];
    int          flags;
    size_t       offset;
    unix_pipe_t *pipe;
    int          sock_id;
} unix_fd_t;

typedef struct {
    bool used;
    char name[32];
    char value[128];
} env_var_t;

static unix_fd_t g_fds[UNIX_MAX_FDS];
static env_var_t g_env[UNIX_MAX_ENV];

static int alloc_fd(void) {
    for (int i = 3; i < UNIX_MAX_FDS; i++) {
        if (g_fds[i].kind == FD_NONE) return i;
    }
    return -EMFILE;
}

void unix_init(void) {
    memset(g_fds, 0, sizeof(g_fds));
    memset(g_env, 0, sizeof(g_env));

    /* Standard Unix descriptors 0, 1, 2 */
    g_fds[0].kind = FD_CONSOLE; g_fds[0].flags = O_RDONLY;
    g_fds[1].kind = FD_CONSOLE; g_fds[1].flags = O_WRONLY;
    g_fds[2].kind = FD_CONSOLE; g_fds[2].flags = O_WRONLY;

    unix_setenv("USER", "miguel");
    unix_setenv("HOME", "/home/miguel");
    unix_setenv("PATH", "/bin:/usr/bin");
    unix_setenv("SHELL", "/bin/sh");
    unix_setenv("TERM", "miguel-256color");
    unix_setenv("HOSTNAME", "miguel-os");
    unix_setenv("PWD", "/home/miguel");
    unix_setenv("?", "0");

    klog("[UNIX] POSIX layer ready (32 FDs, pipes, sockets, env, FHS)");
}

int unix_open(const char *path, int flags, uint32_t mode) {
    if (!path || !path[0]) return -EINVAL;
    char norm[VFS_PATH_MAX];
    vfs_normalize_path(unix_getenv("PWD"), path, norm, sizeof(norm));

    vfs_node_t *node = vfs_resolve(norm);
    if (!node) {
        if (flags & O_CREAT) {
            if (!vfs_create_file(norm)) return -EIO;
            node = vfs_resolve(norm);
            if (!node) return -ENOENT;
            if (mode) vfs_chmod(norm, mode);
        } else {
            return -ENOENT;
        }
    }
    if (node->is_dir) return -EISDIR;
    if ((flags & O_TRUNC) && !node->vread && !node->vwrite) {
        vfs_write_file(norm, "", 0);
    }

    int fd = alloc_fd();
    if (fd < 0) return fd;

    memset(&g_fds[fd], 0, sizeof(g_fds[fd]));
    g_fds[fd].kind   = FD_VFS;
    strncpy(g_fds[fd].path, norm, sizeof(g_fds[fd].path) - 1);
    g_fds[fd].flags  = flags;
    g_fds[fd].offset = (flags & O_APPEND) ? node->size : 0;
    return fd;
}

int unix_close(int fd) {
    if (fd < 0 || fd >= UNIX_MAX_FDS || g_fds[fd].kind == FD_NONE) return -EBADF;
    unix_fd_t *f = &g_fds[fd];

    if (f->kind == FD_PIPE_READ && f->pipe) {
        f->pipe->readers--;
        if (f->pipe->readers <= 0 && f->pipe->writers <= 0) kfree(f->pipe);
    } else if (f->kind == FD_PIPE_WRITE && f->pipe) {
        f->pipe->writers--;
        if (f->pipe->readers <= 0 && f->pipe->writers <= 0) kfree(f->pipe);
    } else if (f->kind == FD_TCP_SOCK) {
        tcp_close(f->sock_id);
    } else if (f->kind == FD_UDP_SOCK) {
        udp_unbind(f->sock_id);
    }

    memset(f, 0, sizeof(*f));
    return 0;
}

ssize_t unix_read(int fd, void *buf, size_t count) {
    if (fd < 0 || fd >= UNIX_MAX_FDS || !buf) return -EBADF;
    unix_fd_t *f = &g_fds[fd];

    if (f->kind == FD_VFS) {
        vfs_node_t *node = vfs_resolve(f->path);
        if (!node || node->is_dir) return -ENOENT;
        if (node->vread) {
            int n = node->vread((char *)buf, count, f->offset);
            if (n > 0) f->offset += (size_t)n;
            return n;
        }
        if (f->offset >= node->size) return 0;
        size_t copy = MIN(count, node->size - f->offset);
        if (node->data && copy > 0) memcpy(buf, node->data + f->offset, copy);
        f->offset += copy;
        return (ssize_t)copy;
    }

    if (f->kind == FD_PIPE_READ && f->pipe) {
        unix_pipe_t *p = f->pipe;
        if (p->count == 0) return 0;
        uint8_t *out = (uint8_t *)buf;
        size_t n = MIN(count, p->count);
        for (size_t i = 0; i < n; i++) {
            out[i] = p->data[p->tail];
            p->tail = (p->tail + 1) % PIPE_BUF_SZ;
        }
        p->count -= n;
        return (ssize_t)n;
    }

    if (f->kind == FD_TCP_SOCK) {
        return tcp_recv(f->sock_id, buf, count, 3000);
    }
    if (f->kind == FD_UDP_SOCK) {
        return udp_recv_timeout(f->sock_id, buf, count, NULL, NULL, 3000);
    }
    return -EBADF;
}

ssize_t unix_write(int fd, const void *buf, size_t count) {
    if (fd < 0 || fd >= UNIX_MAX_FDS || !buf) return -EBADF;
    unix_fd_t *f = &g_fds[fd];

    if (f->kind == FD_CONSOLE) {
        const char *s = (const char *)buf;
        for (size_t i = 0; i < count; i++) serial_putc(s[i]);
        return (ssize_t)count;
    }

    if (f->kind == FD_VFS) {
        vfs_node_t *node = vfs_resolve(f->path);
        if (!node || node->is_dir) return -ENOENT;
        if (node->vwrite) return node->vwrite((const char *)buf, count);

        if (f->flags & O_APPEND) {
            if (!vfs_append_file(f->path, (const char *)buf, count)) return -ENOMEM;
            f->offset = node->size;
            return (ssize_t)count;
        }

        if (f->offset == 0 && count >= node->size) {
            if (!vfs_write_file(f->path, (const char *)buf, count)) return -ENOMEM;
            f->offset = count;
            return (ssize_t)count;
        }

        size_t new_len = MAX(node->size, f->offset + count);
        if (new_len > VFS_MAX_FILE_SIZE) return -ENOMEM;
        char *tmp = (char *)kcalloc(1, new_len + 1);
        if (!tmp) return -ENOMEM;
        if (node->data && node->size > 0) memcpy(tmp, node->data, node->size);
        memcpy(tmp + f->offset, buf, count);
        bool ok = vfs_write_file(f->path, tmp, new_len);
        kfree(tmp);
        if (!ok) return -ENOMEM;
        f->offset += count;
        return (ssize_t)count;
    }

    if (f->kind == FD_PIPE_WRITE && f->pipe) {
        unix_pipe_t *p = f->pipe;
        if (p->readers <= 0) return -EPIPE;
        const uint8_t *in = (const uint8_t *)buf;
        size_t wrote = 0;
        while (wrote < count && p->count < PIPE_BUF_SZ) {
            p->data[p->head] = in[wrote++];
            p->head = (p->head + 1) % PIPE_BUF_SZ;
            p->count++;
        }
        return (ssize_t)wrote;
    }

    if (f->kind == FD_TCP_SOCK) {
        return tcp_send(f->sock_id, buf, count);
    }
    return -EBADF;
}

int64_t unix_lseek(int fd, int64_t offset, int whence) {
    if (fd < 0 || fd >= UNIX_MAX_FDS || g_fds[fd].kind != FD_VFS) return -EBADF;
    vfs_node_t *node = vfs_resolve(g_fds[fd].path);
    if (!node) return -ENOENT;

    int64_t base = 0;
    if (whence == SEEK_SET) base = 0;
    else if (whence == SEEK_CUR) base = (int64_t)g_fds[fd].offset;
    else if (whence == SEEK_END) base = (int64_t)node->size;
    else return -EINVAL;

    int64_t pos = base + offset;
    if (pos < 0) return -EINVAL;
    g_fds[fd].offset = (size_t)pos;
    return pos;
}

int unix_stat(const char *path, struct unix_stat *st) {
    if (!path || !st) return -EINVAL;
    char norm[VFS_PATH_MAX];
    vfs_normalize_path(unix_getenv("PWD"), path, norm, sizeof(norm));
    vfs_node_t *node = vfs_resolve(norm);
    if (!node) return -ENOENT;
    st->st_ino   = node->ino;
    st->st_mode  = node->mode;
    st->st_uid   = node->uid;
    st->st_gid   = node->gid;
    st->st_size  = node->size;
    st->st_mtime = node->mtime;
    return 0;
}

int unix_mkdir(const char *path, uint32_t mode) {
    UNUSED(mode);
    if (!path) return -EINVAL;
    char norm[VFS_PATH_MAX];
    vfs_normalize_path(unix_getenv("PWD"), path, norm, sizeof(norm));
    return vfs_mkdir(norm) ? 0 : -ENOENT;
}

int unix_unlink(const char *path) {
    if (!path) return -EINVAL;
    char norm[VFS_PATH_MAX];
    vfs_normalize_path(unix_getenv("PWD"), path, norm, sizeof(norm));
    return vfs_delete(norm) ? 0 : -ENOENT;
}

int unix_rename(const char *old_path, const char *new_path) {
    if (!old_path || !new_path) return -EINVAL;
    char on[VFS_PATH_MAX], nn[VFS_PATH_MAX];
    vfs_normalize_path(unix_getenv("PWD"), old_path, on, sizeof(on));
    vfs_normalize_path(unix_getenv("PWD"), new_path, nn, sizeof(nn));
    return vfs_rename(on, nn) ? 0 : -ENOENT;
}

int unix_chmod(const char *path, uint32_t mode) {
    if (!path) return -EINVAL;
    char norm[VFS_PATH_MAX];
    vfs_normalize_path(unix_getenv("PWD"), path, norm, sizeof(norm));
    return vfs_chmod(norm, mode) ? 0 : -ENOENT;
}

int unix_pipe(int fds[2]) {
    if (!fds) return -EINVAL;
    int rfd = alloc_fd();
    if (rfd < 0) return rfd;
    g_fds[rfd].kind = FD_PIPE_READ; /* Reserve slot */
    int wfd = alloc_fd();
    if (wfd < 0) { g_fds[rfd].kind = FD_NONE; return wfd; }

    unix_pipe_t *p = (unix_pipe_t *)kcalloc(1, sizeof(unix_pipe_t));
    if (!p) { g_fds[rfd].kind = FD_NONE; return -ENOMEM; }
    p->readers = 1;
    p->writers = 1;

    memset(&g_fds[rfd], 0, sizeof(g_fds[rfd]));
    memset(&g_fds[wfd], 0, sizeof(g_fds[wfd]));
    g_fds[rfd].kind = FD_PIPE_READ;  g_fds[rfd].pipe = p;
    g_fds[wfd].kind = FD_PIPE_WRITE; g_fds[wfd].pipe = p;
    fds[0] = rfd;
    fds[1] = wfd;
    return 0;
}

int unix_dup2(int oldfd, int newfd) {
    if (oldfd < 0 || oldfd >= UNIX_MAX_FDS || g_fds[oldfd].kind == FD_NONE) return -EBADF;
    if (newfd < 0 || newfd >= UNIX_MAX_FDS) return -EBADF;
    if (oldfd == newfd) return newfd;
    if (g_fds[newfd].kind != FD_NONE) unix_close(newfd);
    g_fds[newfd] = g_fds[oldfd];
    if (g_fds[newfd].kind == FD_PIPE_READ && g_fds[newfd].pipe) g_fds[newfd].pipe->readers++;
    if (g_fds[newfd].kind == FD_PIPE_WRITE && g_fds[newfd].pipe) g_fds[newfd].pipe->writers++;
    return newfd;
}

int unix_uname(struct unix_utsname *u) {
    if (!u) return -EINVAL;
    memset(u, 0, sizeof(*u));
    strcpy(u->sysname, "MiguelOS");
    strcpy(u->nodename, "miguel-os");
    strcpy(u->release, "1.0.0-miguel");
    strcpy(u->version, "MiguelKernel 1.0.0 POSIX/x86_64");
    strcpy(u->machine, "x86_64");
    return 0;
}

static bool is_leap(int y) {
    return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0);
}

int64_t unix_time(void) {
    rtc_time_t t;
    rtc_read(&t);
    static const int mdays[12] = { 31,28,31,30,31,30,31,31,30,31,30,31 };
    int64_t days = 0;
    for (int y = 1970; y < (int)t.year; y++) days += is_leap(y) ? 366 : 365;
    for (int m = 1; m < (int)t.month && m <= 12; m++) {
        days += mdays[m - 1];
        if (m == 2 && is_leap((int)t.year)) days++;
    }
    days += (int64_t)t.day - 1;
    return days * 86400LL + (int64_t)t.hour * 3600LL + (int64_t)t.minute * 60LL + (int64_t)t.second;
}

int unix_socket(int domain, int type, int protocol) {
    UNUSED(protocol);
    if (domain != AF_INET) return -EINVAL;
    int fd = alloc_fd();
    if (fd < 0) return fd;

    if (type == SOCK_STREAM) {
        memset(&g_fds[fd], 0, sizeof(g_fds[fd]));
        g_fds[fd].kind = FD_TCP_SOCK;
        g_fds[fd].sock_id = -1;
        return fd;
    } else if (type == SOCK_DGRAM) {
        int id = udp_bind(0);
        if (id < 0) return -ENOMEM;
        memset(&g_fds[fd], 0, sizeof(g_fds[fd]));
        g_fds[fd].kind = FD_UDP_SOCK;
        g_fds[fd].sock_id = id;
        return fd;
    }
    return -EINVAL;
}

int unix_connect(int fd, const struct unix_sockaddr_in *addr) {
    if (fd < 0 || fd >= UNIX_MAX_FDS || !addr) return -EINVAL;
    if (g_fds[fd].kind != FD_TCP_SOCK) return -EBADF;
    int id = tcp_connect(addr->sin_addr, ntohs(addr->sin_port), 4000);
    if (id < 0) return -EIO;
    g_fds[fd].sock_id = id;
    return 0;
}

ssize_t unix_send(int fd, const void *buf, size_t len) {
    if (fd < 0 || fd >= UNIX_MAX_FDS || g_fds[fd].kind != FD_TCP_SOCK) return -EBADF;
    return tcp_send(g_fds[fd].sock_id, buf, len);
}

ssize_t unix_recv(int fd, void *buf, size_t len) {
    if (fd < 0 || fd >= UNIX_MAX_FDS || g_fds[fd].kind != FD_TCP_SOCK) return -EBADF;
    return tcp_recv(g_fds[fd].sock_id, buf, len, 4000);
}

const char *unix_getenv(const char *name) {
    if (!name) return NULL;
    for (int i = 0; i < UNIX_MAX_ENV; i++) {
        if (g_env[i].used && strcmp(g_env[i].name, name) == 0) {
            return g_env[i].value;
        }
    }
    return NULL;
}

int unix_setenv(const char *name, const char *val) {
    if (!name || !name[0]) return -EINVAL;
    for (int i = 0; i < UNIX_MAX_ENV; i++) {
        if (g_env[i].used && strcmp(g_env[i].name, name) == 0) {
            strncpy(g_env[i].value, val ? val : "", sizeof(g_env[i].value) - 1);
            return 0;
        }
    }
    for (int i = 0; i < UNIX_MAX_ENV; i++) {
        if (!g_env[i].used) {
            g_env[i].used = true;
            strncpy(g_env[i].name, name, sizeof(g_env[i].name) - 1);
            strncpy(g_env[i].value, val ? val : "", sizeof(g_env[i].value) - 1);
            return 0;
        }
    }
    return -ENOMEM;
}

int unix_unsetenv(const char *name) {
    if (!name) return -EINVAL;
    for (int i = 0; i < UNIX_MAX_ENV; i++) {
        if (g_env[i].used && strcmp(g_env[i].name, name) == 0) {
            memset(&g_env[i], 0, sizeof(g_env[i]));
            return 0;
        }
    }
    return 0;
}

int unix_env_count(void) {
    int n = 0;
    for (int i = 0; i < UNIX_MAX_ENV; i++) if (g_env[i].used) n++;
    return n;
}

bool unix_env_entry(int idx, const char **name, const char **val) {
    int cur = 0;
    for (int i = 0; i < UNIX_MAX_ENV; i++) {
        if (!g_env[i].used) continue;
        if (cur == idx) {
            if (name) *name = g_env[i].name;
            if (val)  *val  = g_env[i].value;
            return true;
        }
        cur++;
    }
    return false;
}

/* ---- Inline int 0x80 syscall wrapper for genuine ring-0 POSIX self-test ---- */

static inline int64_t sys_call3(uint64_t num, uint64_t a1, uint64_t a2, uint64_t a3) {
    int64_t ret;
    __asm__ volatile (
        "int $0x80"
        : "=a"(ret)
        : "a"(num), "D"(a1), "S"(a2), "d"(a3)
        : "rcx", "r11", "memory"
    );
    return ret;
}

bool unix_run_selftest(char *report, size_t report_sz) {
    bool ok = true;
    char buf[256];
    int passed = 0;

    /* 1. SYS_UNAME */
    struct unix_utsname un;
    if (sys_call3(SYS_UNAME, (uint64_t)(uintptr_t)&un, 0, 0) == 0 &&
        strcmp(un.sysname, "MiguelOS") == 0 && strcmp(un.machine, "x86_64") == 0) {
        passed++;
    } else ok = false;

    /* 2. SYS_GETPID + SYS_TIME */
    int64_t pid = sys_call3(SYS_GETPID, 0, 0, 0);
    int64_t now = sys_call3(SYS_TIME, 0, 0, 0);
    if (pid >= 0 && now > 1700000000LL) passed++;
    else ok = false;

    /* 3. SYS_OPEN/WRITE/LSEEK/READ/STAT/CLOSE/UNLINK */
    const char *path = "/tmp/.posix_selftest";
    const char *msg  = "POSIX-OK-12345";
    int fd = (int)sys_call3(SYS_OPEN, (uint64_t)(uintptr_t)path, O_CREAT | O_RDWR | O_TRUNC, 0644);
    if (fd >= 3) {
        int64_t w = sys_call3(SYS_WRITE, (uint64_t)fd, (uint64_t)(uintptr_t)msg, strlen(msg));
        int64_t l = sys_call3(SYS_LSEEK, (uint64_t)fd, 0, SEEK_SET);
        memset(buf, 0, sizeof(buf));
        int64_t r = sys_call3(SYS_READ, (uint64_t)fd, (uint64_t)(uintptr_t)buf, 64);
        sys_call3(SYS_CLOSE, (uint64_t)fd, 0, 0);

        struct unix_stat st;
        int sr = (int)sys_call3(SYS_STAT, (uint64_t)(uintptr_t)path, (uint64_t)(uintptr_t)&st, 0);
        int ur = (int)sys_call3(SYS_UNLINK, (uint64_t)(uintptr_t)path, 0, 0);
        if (w == (int64_t)strlen(msg) && l == 0 && r == (int64_t)strlen(msg) &&
            strcmp(buf, msg) == 0 && sr == 0 && st.st_size == strlen(msg) && ur == 0) {
            passed++;
        } else ok = false;
    } else ok = false;

    /* 4. SYS_PIPE */
    int pfds[2] = { -1, -1 };
    if (sys_call3(SYS_PIPE, (uint64_t)(uintptr_t)pfds, 0, 0) == 0) {
        const char *pm = "pipe-data";
        sys_call3(SYS_WRITE, (uint64_t)pfds[1], (uint64_t)(uintptr_t)pm, strlen(pm));
        memset(buf, 0, sizeof(buf));
        int64_t pr = sys_call3(SYS_READ, (uint64_t)pfds[0], (uint64_t)(uintptr_t)buf, 32);
        sys_call3(SYS_CLOSE, (uint64_t)pfds[0], 0, 0);
        sys_call3(SYS_CLOSE, (uint64_t)pfds[1], 0, 0);
        if (pr == (int64_t)strlen(pm) && strcmp(buf, pm) == 0) passed++;
        else ok = false;
    } else ok = false;

    /* 5. /dev/null and /dev/zero */
    int nf = (int)sys_call3(SYS_OPEN, (uint64_t)(uintptr_t)"/dev/null", O_RDWR, 0);
    int zf = (int)sys_call3(SYS_OPEN, (uint64_t)(uintptr_t)"/dev/zero", O_RDONLY, 0);
    if (nf >= 3 && zf >= 3) {
        int64_t nw = sys_call3(SYS_WRITE, (uint64_t)nf, (uint64_t)(uintptr_t)"discard", 7);
        int64_t nr = sys_call3(SYS_READ, (uint64_t)nf, (uint64_t)(uintptr_t)buf, 8);
        memset(buf, 0xAA, 8);
        int64_t zr = sys_call3(SYS_READ, (uint64_t)zf, (uint64_t)(uintptr_t)buf, 8);
        sys_call3(SYS_CLOSE, (uint64_t)nf, 0, 0);
        sys_call3(SYS_CLOSE, (uint64_t)zf, 0, 0);
        bool all_zero = true;
        for (int i = 0; i < 8; i++) if (buf[i] != 0) all_zero = false;
        if (nw == 7 && nr == 0 && zr == 8 && all_zero) passed++;
        else ok = false;
    } else ok = false;

    /* 6. /proc/meminfo */
    int pf = (int)sys_call3(SYS_OPEN, (uint64_t)(uintptr_t)"/proc/meminfo", O_RDONLY, 0);
    if (pf >= 3) {
        memset(buf, 0, sizeof(buf));
        int64_t r = sys_call3(SYS_READ, (uint64_t)pf, (uint64_t)(uintptr_t)buf, 128);
        sys_call3(SYS_CLOSE, (uint64_t)pf, 0, 0);
        if (r > 10 && strstr(buf, "MemTotal") != NULL) passed++;
        else ok = false;
    } else ok = false;

    if (report && report_sz > 0) {
        snprintf(report, report_sz,
                 "POSIX self-test %s (%d/6 checks): uname, pid/time, file+stat, pipe, /dev, /proc",
                 ok ? "PASSED" : "FAILED", passed);
    }
    klog("[UNIX] POSIX self-test %s (%d/6)", ok ? "PASSED" : "FAILED", passed);
    return ok;
}
