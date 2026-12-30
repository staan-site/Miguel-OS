#include "vfs.h"
#include "heap.h"
#include "string.h"
#include "serial.h"

static vfs_node_t *g_root = NULL;

static vfs_node_t *alloc_node(const char *name, bool is_dir, vfs_node_t *parent) {
    vfs_node_t *n = (vfs_node_t *)kcalloc(1, sizeof(vfs_node_t));
    if (!n) return NULL;
    strncpy(n->name, name, VFS_NAME_MAX - 1);
    n->is_dir = is_dir;
    n->parent = parent;
    return n;
}

static vfs_node_t *find_child(vfs_node_t *dir, const char *name) {
    if (!dir || !dir->is_dir) return NULL;
    for (vfs_node_t *c = dir->first_child; c; c = c->next_sibling) {
        if (strcmp(c->name, name) == 0) return c;
    }
    return NULL;
}

static void attach_child(vfs_node_t *dir, vfs_node_t *child) {
    child->parent = dir;
    child->next_sibling = NULL;
    if (!dir->first_child) {
        dir->first_child = child;
        return;
    }
    vfs_node_t *tail = dir->first_child;
    while (tail->next_sibling) tail = tail->next_sibling;
    tail->next_sibling = child;
}

void vfs_normalize_path(const char *cwd, const char *path, char *out, size_t out_sz) {
    if (!out || out_sz == 0) return;
    char combined[VFS_PATH_MAX];
    if (!path || path[0] == '\0') {
        strncpy(combined, (cwd && cwd[0]) ? cwd : "/", sizeof(combined) - 1);
    } else if (path[0] == '/') {
        strncpy(combined, path, sizeof(combined) - 1);
    } else {
        const char *base = (cwd && cwd[0]) ? cwd : "/";
        if (strcmp(base, "/") == 0) {
            snprintf(combined, sizeof(combined), "/%s", path);
        } else {
            snprintf(combined, sizeof(combined), "%s/%s", base, path);
        }
    }
    combined[sizeof(combined) - 1] = '\0';

    char parts[32][VFS_NAME_MAX];
    int depth = 0;

    const char *p = combined;
    while (*p) {
        while (*p == '/') p++;
        if (*p == '\0') break;
        char tok[VFS_NAME_MAX];
        size_t ti = 0;
        while (*p && *p != '/' && ti + 1 < VFS_NAME_MAX) {
            tok[ti++] = *p++;
        }
        tok[ti] = '\0';
        while (*p && *p != '/') p++;

        if (strcmp(tok, ".") == 0) {
            continue;
        } else if (strcmp(tok, "..") == 0) {
            if (depth > 0) depth--;
        } else if (depth < 32) {
            strncpy(parts[depth], tok, VFS_NAME_MAX - 1);
            parts[depth][VFS_NAME_MAX - 1] = '\0';
            depth++;
        }
    }

    if (depth == 0) {
        strncpy(out, "/", out_sz - 1);
        out[out_sz - 1] = '\0';
        return;
    }

    out[0] = '\0';
    for (int i = 0; i < depth; i++) {
        size_t cur = strlen(out);
        if (cur + 1 + strlen(parts[i]) + 1 >= out_sz) break;
        strcat(out, "/");
        strcat(out, parts[i]);
    }
}

static bool split_parent(const char *norm_path, char *parent_out, size_t psz,
                         char *name_out, size_t nsz) {
    if (!norm_path || norm_path[0] != '/' || strcmp(norm_path, "/") == 0) {
        return false;
    }
    const char *slash = strrchr(norm_path, '/');
    if (!slash) return false;
    if (slash == norm_path) {
        strncpy(parent_out, "/", psz - 1);
        parent_out[psz - 1] = '\0';
    } else {
        size_t plen = (size_t)(slash - norm_path);
        if (plen >= psz) plen = psz - 1;
        memcpy(parent_out, norm_path, plen);
        parent_out[plen] = '\0';
    }
    strncpy(name_out, slash + 1, nsz - 1);
    name_out[nsz - 1] = '\0';
    return name_out[0] != '\0';
}

vfs_node_t *vfs_resolve(const char *path) {
    if (!g_root || !path) return NULL;
    char norm[VFS_PATH_MAX];
    vfs_normalize_path("/", path, norm, sizeof(norm));
    if (strcmp(norm, "/") == 0) return g_root;

    vfs_node_t *cur = g_root;
    const char *p = norm;
    while (*p) {
        while (*p == '/') p++;
        if (*p == '\0') break;
        char tok[VFS_NAME_MAX];
        size_t ti = 0;
        while (*p && *p != '/' && ti + 1 < VFS_NAME_MAX) {
            tok[ti++] = *p++;
        }
        tok[ti] = '\0';
        cur = find_child(cur, tok);
        if (!cur) return NULL;
    }
    return cur;
}

bool vfs_mkdir(const char *path) {
    char norm[VFS_PATH_MAX], parent_path[VFS_PATH_MAX], name[VFS_NAME_MAX];
    vfs_normalize_path("/", path, norm, sizeof(norm));
    if (strcmp(norm, "/") == 0) return true;
    if (!split_parent(norm, parent_path, sizeof(parent_path), name, sizeof(name))) return false;

    vfs_node_t *parent = vfs_resolve(parent_path);
    if (!parent || !parent->is_dir) return false;
    vfs_node_t *existing = find_child(parent, name);
    if (existing) return existing->is_dir;

    vfs_node_t *dir = alloc_node(name, true, parent);
    if (!dir) return false;
    attach_child(parent, dir);
    return true;
}

bool vfs_create_file(const char *path) {
    char norm[VFS_PATH_MAX], parent_path[VFS_PATH_MAX], name[VFS_NAME_MAX];
    vfs_normalize_path("/", path, norm, sizeof(norm));
    if (!split_parent(norm, parent_path, sizeof(parent_path), name, sizeof(name))) return false;

    vfs_node_t *parent = vfs_resolve(parent_path);
    if (!parent || !parent->is_dir) return false;
    vfs_node_t *existing = find_child(parent, name);
    if (existing) return !existing->is_dir;

    vfs_node_t *file = alloc_node(name, false, parent);
    if (!file) return false;
    attach_child(parent, file);
    return true;
}

bool vfs_write_file(const char *path, const char *data, size_t len) {
    if (len > VFS_MAX_FILE_SIZE) return false;
    if (!vfs_create_file(path)) return false;
    vfs_node_t *file = vfs_resolve(path);
    if (!file || file->is_dir) return false;

    if (len == 0) {
        if (file->data) {
            kfree(file->data);
            file->data = NULL;
        }
        file->size = 0;
        file->capacity = 0;
        return true;
    }

    size_t need = ALIGN_UP(len + 1, 64);
    if (need > file->capacity || !file->data) {
        uint8_t *buf = (uint8_t *)kmalloc(need);
        if (!buf) return false;
        if (file->data) kfree(file->data);
        file->data = buf;
        file->capacity = need;
    }

    if (data) memcpy(file->data, data, len);
    file->data[len] = '\0';
    file->size = len;
    return true;
}

bool vfs_read_file(const char *path, char *out, size_t max_len, size_t *out_len) {
    vfs_node_t *file = vfs_resolve(path);
    if (!file || file->is_dir) return false;
    if (out_len) *out_len = file->size;
    if (!out || max_len == 0) return true;

    size_t copy = MIN(file->size, max_len - 1);
    if (file->data && copy > 0) {
        memcpy(out, file->data, copy);
    }
    out[copy] = '\0';
    return true;
}

bool vfs_delete(const char *path) {
    char norm[VFS_PATH_MAX];
    vfs_normalize_path("/", path, norm, sizeof(norm));
    if (strcmp(norm, "/") == 0) return false;

    vfs_node_t *node = vfs_resolve(norm);
    if (!node || !node->parent) return false;
    if (node->is_dir && node->first_child != NULL) return false;

    vfs_node_t *p = node->parent;
    if (p->first_child == node) {
        p->first_child = node->next_sibling;
    } else {
        vfs_node_t *prev = p->first_child;
        while (prev && prev->next_sibling != node) prev = prev->next_sibling;
        if (prev) prev->next_sibling = node->next_sibling;
    }
    if (node->data) kfree(node->data);
    kfree(node);
    return true;
}

int vfs_list_dir(const char *path, vfs_dirent_t *entries, size_t max_entries) {
    vfs_node_t *dir = vfs_resolve(path);
    if (!dir || !dir->is_dir) return -1;

    int count = 0;
    for (vfs_node_t *c = dir->first_child; c && (size_t)count < max_entries; c = c->next_sibling) {
        strncpy(entries[count].name, c->name, VFS_NAME_MAX - 1);
        entries[count].name[VFS_NAME_MAX - 1] = '\0';
        entries[count].is_dir = c->is_dir;
        entries[count].size   = c->size;
        count++;
    }
    return count;
}

static void count_recursive(const vfs_node_t *n, size_t *nodes, size_t *bytes) {
    if (!n) return;
    (*nodes)++;
    if (!n->is_dir) (*bytes) += n->size;
    for (const vfs_node_t *c = n->first_child; c; c = c->next_sibling) {
        count_recursive(c, nodes, bytes);
    }
}

void vfs_get_stats(size_t *node_count, size_t *file_bytes) {
    size_t nodes = 0, bytes = 0;
    count_recursive(g_root, &nodes, &bytes);
    if (node_count) *node_count = nodes;
    if (file_bytes) *file_bytes = bytes;
}

static void write_str(const char *path, const char *text) {
    vfs_write_file(path, text, strlen(text));
}

void vfs_init(void) {
    g_root = alloc_node("/", true, NULL);
    if (!g_root) {
        klog("[VFS] Error: failed to allocate root directory");
        return;
    }

    vfs_mkdir("/etc");
    vfs_mkdir("/home");
    vfs_mkdir("/home/miguel");
    vfs_mkdir("/docs");
    vfs_mkdir("/tmp");

    write_str("/README.md",
        "# Miguel OS 1.0 (x86_64)\n"
        "\n"
        "Welcome to Miguel OS, an open-source 64-bit operating system\n"
        "coded in freestanding C with its own custom kernel\n"
        "(MiguelKernel) and graphical desktop environment (MDE).\n"
        "\n"
        "Licensed under the Apache License, Version 2.0.\n");

    write_str("/LICENSE",
        "Apache License, Version 2.0 (January 2004)\n"
        "http://www.apache.org/licenses/\n"
        "\n"
        "See the repository LICENSE file for the complete license text.\n");

    write_str("/etc/os-release",
        "NAME=\"Miguel OS\"\n"
        "VERSION=\"1.0.0\"\n"
        "ID=miguel\n"
        "PRETTY_NAME=\"Miguel OS 1.0.0 (x86_64)\"\n"
        "KERNEL=\"MiguelKernel 1.0.0\"\n"
        "DESKTOP=\"Miguel Desktop Environment (MDE)\"\n"
        "LICENSE=\"Apache-2.0\"\n");

    write_str("/etc/motd",
        "Miguel OS 1.0 - Open-source x86_64 Operating System in C\n"
        "Type 'help' to see available commands.\n");

    write_str("/home/miguel/welcome.txt",
        "Welcome to Miguel OS 1.0!\n"
        "-------------------------\n"
        "You are running MiguelKernel (x86_64)\n"
        "with the Miguel Desktop Environment.\n"
        "\n"
        "Try these apps from the desktop:\n"
        " - Terminal: full shell + sysinfo\n"
        " - Files: browse/edit RamFS files\n"
        " - Notes: edit and save text files\n"
        " - Calculator: fixed-point math\n"
        " - System: live CPU, RAM & tasks\n"
        " - Paint: draw on a truecolor canvas\n"
        " - Settings: live themes & hardware\n"
        "\n"
        "Shortcuts:\n"
        " Ctrl+Alt+T  Open Terminal\n"
        " Alt+Tab     Switch window\n"
        " Alt+F4      Close window\n");

    write_str("/home/miguel/notes.txt",
        "Miguel OS Roadmap:\n"
        "[x] x86_64 Multiboot2 kernel\n"
        "[x] GDT/TSS, IDT, PIC, PIT, RTC\n"
        "[x] PMM bitmap, VMM, Kernel Heap\n"
        "[x] PS/2 Keyboard & Mouse drivers\n"
        "[x] Double-buffered compositor\n"
        "[x] RamFS VFS + 7 GUI apps\n"
        "[x] Hybrid BIOS + UEFI ISO\n"
        "[ ] Next: FAT32 disk & networking\n");

    write_str("/docs/architecture.txt",
        "MiguelKernel 1.0 Architecture\n"
        "=============================\n"
        "CPU Mode : x86_64 Long Mode (4 GiB identity + high MMIO map)\n"
        "Boot     : GRUB2 Multiboot2 (Legacy BIOS El Torito + UEFI)\n"
        "Memory   : 4 KiB PMM bitmap + coalescing kernel heap\n"
        "Tasks    : Cooperative stack-switched kernel threads\n"
        "Syscalls : Software interrupt int 0x80\n"
        "Drivers  : COM1, PIC, PIT (100Hz), RTC, PCI, PS/2 Kbd/Mouse, FB\n"
        "Graphics : 32-bit XRGB double-buffered 2D engine + 8x16 font\n");

    write_str("/docs/shortcuts.txt",
        "Miguel Desktop Environment Shortcuts\n"
        "====================================\n"
        "Ctrl+Alt+T : Launch or focus Terminal\n"
        "Alt+Tab    : Cycle open windows\n"
        "Alt+F4     : Close focused window\n"
        "Double-click desktop icon : Launch app\n"
        "Drag titlebar : Move window\n");

    size_t nodes = 0, bytes = 0;
    vfs_get_stats(&nodes, &bytes);
    klog("[VFS] RamFS initialized: %u nodes, %u bytes preloaded", (unsigned)nodes, (unsigned)bytes);
}
