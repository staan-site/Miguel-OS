#ifndef MIGUEL_UNIX_H
#define MIGUEL_UNIX_H

#include "types.h"
#include "vfs.h"

/* Errno values */
#define EPERM   1
#define ENOENT  2
#define EIO     5
#define EBADF   9
#define ENOMEM  12
#define EACCES  13
#define EEXIST  17
#define ENOTDIR 20
#define EISDIR  21
#define EINVAL  22
#define EMFILE  24
#define EPIPE   32
#define ENOSYS  38

/* open() flags */
#define O_RDONLY 0x0000
#define O_WRONLY 0x0001
#define O_RDWR   0x0002
#define O_CREAT  0x0040
#define O_TRUNC  0x0200
#define O_APPEND 0x0400

/* lseek() whence */
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

/* Socket constants */
#define AF_INET     2
#define SOCK_STREAM 1
#define SOCK_DGRAM  2

#define UNIX_MAX_FDS 32
#define UNIX_MAX_ENV 32

struct unix_stat {
    uint32_t st_ino;
    uint32_t st_mode;
    uint32_t st_uid;
    uint32_t st_gid;
    uint64_t st_size;
    uint64_t st_mtime;
};

struct unix_utsname {
    char sysname[32];
    char nodename[32];
    char release[32];
    char version[64];
    char machine[32];
};

struct unix_sockaddr_in {
    uint16_t sin_family;
    uint16_t sin_port;   /* network byte order */
    uint32_t sin_addr;   /* network byte order */
    uint8_t  sin_zero[8];
};

void        unix_init(void);
int         unix_open(const char *path, int flags, uint32_t mode);
int         unix_close(int fd);
ssize_t     unix_read(int fd, void *buf, size_t count);
ssize_t     unix_write(int fd, const void *buf, size_t count);
int64_t     unix_lseek(int fd, int64_t offset, int whence);
int         unix_stat(const char *path, struct unix_stat *st);
int         unix_mkdir(const char *path, uint32_t mode);
int         unix_unlink(const char *path);
int         unix_rename(const char *old_path, const char *new_path);
int         unix_chmod(const char *path, uint32_t mode);
int         unix_pipe(int fds[2]);
int         unix_dup2(int oldfd, int newfd);
int         unix_uname(struct unix_utsname *u);
int64_t     unix_time(void);
int         unix_socket(int domain, int type, int protocol);
int         unix_connect(int fd, const struct unix_sockaddr_in *addr);
ssize_t     unix_send(int fd, const void *buf, size_t len);
ssize_t     unix_recv(int fd, void *buf, size_t len);

const char *unix_getenv(const char *name);
int         unix_setenv(const char *name, const char *val);
int         unix_unsetenv(const char *name);
int         unix_env_count(void);
bool        unix_env_entry(int idx, const char **name, const char **val);

bool        unix_run_selftest(char *report, size_t report_sz);

#endif /* MIGUEL_UNIX_H */
