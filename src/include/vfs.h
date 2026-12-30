#ifndef MIGUEL_VFS_H
#define MIGUEL_VFS_H

#include "types.h"

#define VFS_NAME_MAX      64
#define VFS_PATH_MAX      256
#define VFS_MAX_FILE_SIZE 65536

/* POSIX file mode bits */
#define S_IFMT   0170000U
#define S_IFDIR  0040000U
#define S_IFCHR  0020000U
#define S_IFREG  0100000U

#define S_ISDIR(m) (((m) & S_IFMT) == S_IFDIR)
#define S_ISCHR(m) (((m) & S_IFMT) == S_IFCHR)
#define S_ISREG(m) (((m) & S_IFMT) == S_IFREG)

typedef int (*vfs_vread_fn)(char *out, size_t max_len, size_t offset);
typedef int (*vfs_vwrite_fn)(const char *data, size_t len);

typedef struct vfs_node {
    char             name[VFS_NAME_MAX];
    bool             is_dir;
    uint32_t         ino;
    uint32_t         mode;
    uint32_t         uid;
    uint32_t         gid;
    uint64_t         mtime;
    size_t           size;
    size_t           capacity;
    uint8_t         *data;
    vfs_vread_fn     vread;
    vfs_vwrite_fn    vwrite;
    struct vfs_node *parent;
    struct vfs_node *first_child;
    struct vfs_node *next_sibling;
} vfs_node_t;

typedef struct {
    char     name[VFS_NAME_MAX];
    bool     is_dir;
    uint32_t ino;
    uint32_t mode;
    uint32_t uid;
    uint32_t gid;
    size_t   size;
} vfs_dirent_t;

void        vfs_init(void);
void        vfs_normalize_path(const char *cwd, const char *path, char *out, size_t out_sz);
vfs_node_t *vfs_resolve(const char *path);
bool        vfs_mkdir(const char *path);
bool        vfs_create_file(const char *path);
bool        vfs_register_virtual(const char *path, uint32_t mode,
                                 vfs_vread_fn vread, vfs_vwrite_fn vwrite);
bool        vfs_write_file(const char *path, const char *data, size_t len);
bool        vfs_append_file(const char *path, const char *data, size_t len);
bool        vfs_read_file(const char *path, char *out, size_t max_len, size_t *out_len);
bool        vfs_delete(const char *path);
bool        vfs_rename(const char *old_path, const char *new_path);
bool        vfs_chmod(const char *path, uint32_t mode);
bool        vfs_copy_file(const char *src_path, const char *dst_path);
int         vfs_list_dir(const char *path, vfs_dirent_t *entries, size_t max_entries);
void        vfs_get_stats(size_t *node_count, size_t *file_bytes);

#endif /* MIGUEL_VFS_H */
