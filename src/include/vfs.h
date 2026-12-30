#ifndef MIGUEL_VFS_H
#define MIGUEL_VFS_H

#include "types.h"

#define VFS_NAME_MAX      64
#define VFS_PATH_MAX      256
#define VFS_MAX_FILE_SIZE 65536

typedef struct vfs_node {
    char             name[VFS_NAME_MAX];
    bool             is_dir;
    size_t           size;
    size_t           capacity;
    uint8_t         *data;
    struct vfs_node *parent;
    struct vfs_node *first_child;
    struct vfs_node *next_sibling;
} vfs_node_t;

typedef struct {
    char   name[VFS_NAME_MAX];
    bool   is_dir;
    size_t size;
} vfs_dirent_t;

void        vfs_init(void);
void        vfs_normalize_path(const char *cwd, const char *path, char *out, size_t out_sz);
vfs_node_t *vfs_resolve(const char *path);
bool        vfs_mkdir(const char *path);
bool        vfs_create_file(const char *path);
bool        vfs_write_file(const char *path, const char *data, size_t len);
bool        vfs_read_file(const char *path, char *out, size_t max_len, size_t *out_len);
bool        vfs_delete(const char *path);
int         vfs_list_dir(const char *path, vfs_dirent_t *entries, size_t max_entries);
void        vfs_get_stats(size_t *node_count, size_t *file_bytes);

#endif /* MIGUEL_VFS_H */
