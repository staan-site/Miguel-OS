#include "vfs.h"
#include "heap.h"
#include "pmm.h"
#include "pit.h"
#include "rtc.h"
#include "cpuid.h"
#include "net.h"
#include "string.h"
#include "serial.h"

static vfs_node_t *g_root = NULL;
static uint32_t g_next_ino = 1;
static uint64_t g_rng_state = 0x9E3779B97F4A7C15ULL;

static uint64_t approx_now(void) {
    return 1798650000ULL + (pit_get_uptime_ms() / 1000ULL);
}

static vfs_node_t *alloc_node(const char *name, bool is_dir, uint32_t mode, vfs_node_t *parent) {
    vfs_node_t *n = (vfs_node_t *)kcalloc(1, sizeof(vfs_node_t));
    if (!n) return NULL;
    strncpy(n->name, name, VFS_NAME_MAX - 1);
    n->is_dir = is_dir;
    n->ino    = g_next_ino++;
    n->mode   = mode ? mode : (is_dir ? (S_IFDIR | 0755U) : (S_IFREG | 0644U));
    n->uid    = 1000;
    n->gid    = 1000;
    n->mtime  = approx_now();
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

static void detach_child(vfs_node_t *node) {
    if (!node || !node->parent) return;
    vfs_node_t *p = node->parent;
    if (p->first_child == node) {
        p->first_child = node->next_sibling;
    } else {
        vfs_node_t *prev = p->first_child;
        while (prev && prev->next_sibling != node) prev = prev->next_sibling;
        if (prev) prev->next_sibling = node->next_sibling;
    }
    node->next_sibling = NULL;
}

/* ---- Dynamic /dev and /proc virtual file handlers ---- */

static int vread_null(char *out, size_t max_len, size_t offset) {
    UNUSED(out); UNUSED(max_len); UNUSED(offset);
    return 0;
}

static int vwrite_null(const char *data, size_t len) {
    UNUSED(data);
    return (int)len;
}

static int vread_zero(char *out, size_t max_len, size_t offset) {
    UNUSED(offset);
    if (!out || max_len == 0) return 0;
    size_t n = MIN(max_len, (size_t)256);
    memset(out, 0, n);
    return (int)n;
}

static int vread_urandom(char *out, size_t max_len, size_t offset) {
    UNUSED(offset);
    if (!out || max_len == 0) return 0;
    size_t n = MIN(max_len, (size_t)64);
    for (size_t i = 0; i < n; i++) {
        g_rng_state = g_rng_state * 6364136223846793005ULL + 1442695040888963407ULL;
        out[i] = (char)((g_rng_state >> 33) & 0xFF);
    }
    return (int)n;
}

static int vwrite_tty(const char *data, size_t len) {
    for (size_t i = 0; i < len; i++) serial_putc(data[i]);
    return (int)len;
}

static int slice_str(const char *src, char *out, size_t max_len, size_t offset) {
    size_t slen = strlen(src);
    if (offset >= slen) return 0;
    size_t copy = MIN(slen - offset, max_len);
    memcpy(out, src + offset, copy);
    return (int)copy;
}

static int vread_proc_version(char *out, size_t max_len, size_t offset) {
    const char *s = "MiguelOS version 1.0.0 (MiguelKernel x86_64) gcc 13 POSIX-compat\n";
    return slice_str(s, out, max_len, offset);
}

static int vread_proc_cpuinfo(char *out, size_t max_len, size_t offset) {
    const cpu_info_t *c = cpuid_get_info();
    char buf[512];
    snprintf(buf, sizeof(buf),
             "processor\t: 0\n"
             "vendor_id\t: %s\n"
             "model name\t: %s\n"
             "cpu family\t: %u\n"
             "model\t\t: %u\n"
             "stepping\t: %u\n"
             "flags\t\t: %s%s%s%s%s%s\n",
             c->vendor, c->brand, c->family, c->model, c->stepping,
             c->has_fpu ? "fpu " : "", c->has_pae ? "pae " : "",
             c->has_apic ? "apic " : "", c->has_sse ? "sse " : "",
             c->has_sse2 ? "sse2 " : "", c->has_avx ? "avx" : "");
    return slice_str(buf, out, max_len, offset);
}

static int vread_proc_meminfo(char *out, size_t max_len, size_t offset) {
    pmm_stats_t pm;
    heap_stats_t hp;
    pmm_get_stats(&pm);
    heap_get_stats(&hp);
    char buf[512];
    snprintf(buf, sizeof(buf),
             "MemTotal:     %8llu kB\n"
             "MemFree:      %8llu kB\n"
             "MemUsed:      %8llu kB\n"
             "HeapTotal:    %8zu kB\n"
             "HeapUsed:     %8zu kB\n"
             "HeapFree:     %8zu kB\n",
             (unsigned long long)(pm.total_bytes / 1024ULL),
             (unsigned long long)(pm.free_bytes / 1024ULL),
             (unsigned long long)(pm.used_bytes / 1024ULL),
             hp.total_bytes / 1024,
             hp.used_bytes / 1024,
             hp.free_bytes / 1024);
    return slice_str(buf, out, max_len, offset);
}

static int vread_proc_uptime(char *out, size_t max_len, size_t offset) {
    uint64_t ms = pit_get_uptime_ms();
    char buf[64];
    snprintf(buf, sizeof(buf), "%llu.%02llu %llu.%02llu\n",
             (unsigned long long)(ms / 1000ULL), (unsigned long long)((ms / 10ULL) % 100ULL),
             (unsigned long long)(ms / 1000ULL), (unsigned long long)((ms / 10ULL) % 100ULL));
    return slice_str(buf, out, max_len, offset);
}

static int vread_proc_net(char *out, size_t max_len, size_t offset) {
    const net_state_t *ns = net_get_state();
    char sip[20], snm[20], sgw[20], sdns[20], buf[512];
    net_ip_to_str(ns->ip, sip, sizeof(sip));
    net_ip_to_str(ns->netmask, snm, sizeof(snm));
    net_ip_to_str(ns->gateway, sgw, sizeof(sgw));
    net_ip_to_str(ns->dns, sdns, sizeof(sdns));
    snprintf(buf, sizeof(buf),
             "Interface: %s\n"
             "Link:      %s\n"
             "MAC:       %02x:%02x:%02x:%02x:%02x:%02x\n"
             "IPv4:      %s\n"
             "Netmask:   %s\n"
             "Gateway:   %s\n"
             "DNS:       %s\n"
             "RX:        %llu packets (%llu bytes)\n"
             "TX:        %llu packets (%llu bytes)\n",
             ns->ready ? ns->nic_name : "none",
             ns->dhcp_ok ? "UP (DHCP)" : (ns->ready ? "UP (no IP)" : "DOWN"),
             ns->mac[0], ns->mac[1], ns->mac[2], ns->mac[3], ns->mac[4], ns->mac[5],
             sip, snm, sgw, sdns,
             (unsigned long long)ns->rx_packets, (unsigned long long)ns->rx_bytes,
             (unsigned long long)ns->tx_packets, (unsigned long long)ns->tx_bytes);
    return slice_str(buf, out, max_len, offset);
}

/* ---- Path handling & VFS ops ---- */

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

    vfs_node_t *dir = alloc_node(name, true, S_IFDIR | 0755U, parent);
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

    vfs_node_t *file = alloc_node(name, false, S_IFREG | 0644U, parent);
    if (!file) return false;
    attach_child(parent, file);
    return true;
}

bool vfs_register_virtual(const char *path, uint32_t mode,
                          vfs_vread_fn vread, vfs_vwrite_fn vwrite) {
    if (!vfs_create_file(path)) return false;
    vfs_node_t *node = vfs_resolve(path);
    if (!node || node->is_dir) return false;
    node->mode   = mode;
    node->uid    = 0;
    node->gid    = 0;
    node->vread  = vread;
    node->vwrite = vwrite;
    return true;
}

bool vfs_write_file(const char *path, const char *data, size_t len) {
    if (len > VFS_MAX_FILE_SIZE) return false;
    if (!vfs_create_file(path)) return false;
    vfs_node_t *file = vfs_resolve(path);
    if (!file || file->is_dir) return false;

    if (file->vwrite) {
        file->vwrite(data ? data : "", len);
        return true;
    }

    if (len == 0) {
        if (file->data) { kfree(file->data); file->data = NULL; }
        file->size = 0;
        file->capacity = 0;
        file->mtime = approx_now();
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
    file->mtime = approx_now();
    return true;
}

bool vfs_append_file(const char *path, const char *data, size_t len) {
    if (!data || len == 0) return vfs_create_file(path);
    vfs_node_t *file = vfs_resolve(path);
    if (!file) return vfs_write_file(path, data, len);
    if (file->is_dir) return false;
    if (file->vwrite) { file->vwrite(data, len); return true; }
    if (file->size + len > VFS_MAX_FILE_SIZE) return false;

    size_t new_len = file->size + len;
    size_t need = ALIGN_UP(new_len + 1, 64);
    if (need > file->capacity || !file->data) {
        uint8_t *buf = (uint8_t *)kmalloc(need);
        if (!buf) return false;
        if (file->data && file->size > 0) memcpy(buf, file->data, file->size);
        if (file->data) kfree(file->data);
        file->data = buf;
        file->capacity = need;
    }
    memcpy(file->data + file->size, data, len);
    file->size = new_len;
    file->data[new_len] = '\0';
    file->mtime = approx_now();
    return true;
}

bool vfs_read_file(const char *path, char *out, size_t max_len, size_t *out_len) {
    vfs_node_t *file = vfs_resolve(path);
    if (!file || file->is_dir) return false;

    if (file->vread) {
        if (!out || max_len == 0) {
            if (out_len) *out_len = 0;
            return true;
        }
        int n = file->vread(out, max_len - 1, 0);
        if (n < 0) n = 0;
        out[n] = '\0';
        if (out_len) *out_len = (size_t)n;
        return true;
    }

    if (out_len) *out_len = file->size;
    if (!out || max_len == 0) return true;
    size_t copy = MIN(file->size, max_len - 1);
    if (file->data && copy > 0) memcpy(out, file->data, copy);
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

    detach_child(node);
    if (node->data) kfree(node->data);
    kfree(node);
    return true;
}

bool vfs_rename(const char *old_path, const char *new_path) {
    char onorm[VFS_PATH_MAX], nnorm[VFS_PATH_MAX];
    char nparent_path[VFS_PATH_MAX], nname[VFS_NAME_MAX];
    vfs_normalize_path("/", old_path, onorm, sizeof(onorm));
    vfs_normalize_path("/", new_path, nnorm, sizeof(nnorm));
    if (strcmp(onorm, "/") == 0) return false;

    vfs_node_t *node = vfs_resolve(onorm);
    if (!node) return false;
    if (!split_parent(nnorm, nparent_path, sizeof(nparent_path), nname, sizeof(nname))) return false;
    vfs_node_t *nparent = vfs_resolve(nparent_path);
    if (!nparent || !nparent->is_dir) return false;

    vfs_node_t *conflict = find_child(nparent, nname);
    if (conflict && conflict != node) {
        if (conflict->is_dir) return false;
        detach_child(conflict);
        if (conflict->data) kfree(conflict->data);
        kfree(conflict);
    }

    detach_child(node);
    strncpy(node->name, nname, VFS_NAME_MAX - 1);
    node->name[VFS_NAME_MAX - 1] = '\0';
    attach_child(nparent, node);
    node->mtime = approx_now();
    return true;
}

bool vfs_chmod(const char *path, uint32_t mode) {
    vfs_node_t *node = vfs_resolve(path);
    if (!node) return false;
    node->mode = (node->mode & S_IFMT) | (mode & 0777U);
    return true;
}

bool vfs_copy_file(const char *src_path, const char *dst_path) {
    char *buf = (char *)kmalloc(VFS_MAX_FILE_SIZE + 1);
    if (!buf) return false;
    size_t len = 0;
    bool ok = false;
    if (vfs_read_file(src_path, buf, VFS_MAX_FILE_SIZE + 1, &len)) {
        ok = vfs_write_file(dst_path, buf, len);
    }
    kfree(buf);
    return ok;
}

int vfs_list_dir(const char *path, vfs_dirent_t *entries, size_t max_entries) {
    vfs_node_t *dir = vfs_resolve(path);
    if (!dir || !dir->is_dir) return -1;

    int count = 0;
    for (vfs_node_t *c = dir->first_child; c && (size_t)count < max_entries; c = c->next_sibling) {
        strncpy(entries[count].name, c->name, VFS_NAME_MAX - 1);
        entries[count].name[VFS_NAME_MAX - 1] = '\0';
        entries[count].is_dir = c->is_dir;
        entries[count].ino    = c->ino;
        entries[count].mode   = c->mode;
        entries[count].uid    = c->uid;
        entries[count].gid    = c->gid;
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
    g_root = alloc_node("/", true, S_IFDIR | 0755U, NULL);
    if (!g_root) {
        klog("[VFS] Error: failed to allocate root directory");
        return;
    }
    g_root->uid = 0;
    g_root->gid = 0;

    /* Standard Unix FHS layout */
    const char *dirs[] = {
        "/bin", "/sbin", "/etc", "/dev", "/proc", "/tmp",
        "/usr", "/usr/bin", "/var", "/var/log",
        "/home", "/home/miguel", "/root", "/docs"
    };
    for (size_t i = 0; i < ARRAY_LEN(dirs); i++) vfs_mkdir(dirs[i]);

    /* Virtual device & proc files */
    vfs_register_virtual("/dev/null",    S_IFCHR | 0666U, vread_null,    vwrite_null);
    vfs_register_virtual("/dev/zero",    S_IFCHR | 0666U, vread_zero,    vwrite_null);
    vfs_register_virtual("/dev/urandom", S_IFCHR | 0444U, vread_urandom, NULL);
    vfs_register_virtual("/dev/tty",     S_IFCHR | 0666U, vread_null,    vwrite_tty);

    vfs_register_virtual("/proc/version", S_IFREG | 0444U, vread_proc_version, NULL);
    vfs_register_virtual("/proc/cpuinfo", S_IFREG | 0444U, vread_proc_cpuinfo, NULL);
    vfs_register_virtual("/proc/meminfo", S_IFREG | 0444U, vread_proc_meminfo, NULL);
    vfs_register_virtual("/proc/uptime",  S_IFREG | 0444U, vread_proc_uptime,  NULL);
    vfs_register_virtual("/proc/net",     S_IFREG | 0444U, vread_proc_net,     NULL);

    /* Standard Unix /etc configuration files */
    write_str("/etc/passwd",
        "root:x:0:0:root:/root:/bin/sh\n"
        "miguel:x:1000:1000:Miguel User:/home/miguel:/bin/sh\n");
    write_str("/etc/group",
        "root:x:0:\n"
        "miguel:x:1000:\n");
    write_str("/etc/hostname", "miguel-os\n");
    write_str("/etc/hosts",
        "127.0.0.1 localhost\n"
        "127.0.0.1 miguel-os\n");
    write_str("/etc/resolv.conf",
        "# Updated automatically by DHCP\n"
        "nameserver 1.1.1.1\n"
        "nameserver 8.8.8.8\n");
    write_str("/etc/profile",
        "export USER=miguel\n"
        "export HOME=/home/miguel\n"
        "export PATH=/bin:/usr/bin\n"
        "export SHELL=/bin/sh\n");
    write_str("/etc/os-release",
        "NAME=\"Miguel OS\"\n"
        "VERSION=\"1.0.0\"\n"
        "ID=miguel\n"
        "PRETTY_NAME=\"Miguel OS 1.0.0 (x86_64)\"\n"
        "KERNEL=\"MiguelKernel 1.0.0\"\n"
        "DESKTOP=\"Miguel Desktop Environment (MDE)\"\n"
        "POSIX_COMPAT=\"FHS + /dev + /proc + int 0x80\"\n"
        "LICENSE=\"Apache-2.0\"\n");
    write_str("/etc/motd",
        "Miguel OS 1.0 - Unix-compatible x86_64 OS with live TCP/IP Internet\n"
        "Type 'help' for shell commands, 'posix-test' or 'curl http://example.com'.\n");

    write_str("/README.md",
        "# Miguel OS 1.0 (x86_64)\n\n"
        "Open-source 64-bit OS with real TCP/IP networking (e1000/RTL8139),\n"
        "DHCP, DNS, HTTP/1.1, Web Browser, and Unix/POSIX compatibility.\n"
        "Licensed under Apache License 2.0.\n");
    write_str("/LICENSE",
        "Apache License, Version 2.0 (January 2004)\nhttp://www.apache.org/licenses/\n");

    write_str("/home/miguel/welcome.txt",
        "Welcome to Miguel OS 1.0!\n"
        "-------------------------\n"
        "NOW WITH REAL INTERNET & UNIX COMPAT!\n"
        "\n"
        "Try in Terminal:\n"
        "  ifconfig\n"
        "  ping 10.0.2.2 2\n"
        "  nslookup example.com\n"
        "  curl http://example.com\n"
        "  posix-test\n"
        "  cat /proc/meminfo | grep Mem\n"
        "  sh /home/miguel/hello.sh\n"
        "\n"
        "Or launch the Browser app to\n"
        "browse real websites over HTTP!\n");
    write_str("/home/miguel/notes.txt",
        "Miguel OS v1.0 Roadmap:\n"
        "[x] x86_64 Multiboot2 kernel\n"
        "[x] Real Internet (e1000/RTL8139)\n"
        "[x] DHCP + DNS + ICMP + UDP + TCP\n"
        "[x] HTTP/1.1 client + Web Browser\n"
        "[x] Unix FHS, /dev, /proc, POSIX\n"
        "[x] Pipes, redirection & sh scripts\n");

    write_str("/home/miguel/hello.sh",
        "#!/bin/sh\n"
        "echo Hello from Unix shell on Miguel OS!\n"
        "uname -a\n"
        "id\n"
        "cat /proc/uptime\n");
    vfs_chmod("/home/miguel/hello.sh", 0755);

    write_str("/usr/bin/netcheck",
        "#!/bin/sh\n"
        "ifconfig\n"
        "cat /etc/resolv.conf\n"
        "nslookup example.com\n");
    vfs_chmod("/usr/bin/netcheck", 0755);

    write_str("/docs/architecture.txt",
        "MiguelKernel 1.0 Architecture\n"
        "=============================\n"
        "CPU Mode : x86_64 Long Mode\n"
        "Network  : e1000 / RTL8139 + ARP/IPv4/ICMP/UDP/DHCP/DNS/TCP/HTTP\n"
        "Unix     : FHS, /dev, /proc, POSIX FDs, pipes, sockets, ELF64\n"
        "Desktop  : MDE compositor + 8 built-in GUI apps incl. Browser\n");
    write_str("/docs/shortcuts.txt",
        "Ctrl+Alt+T : Terminal\nAlt+Tab : Switch window\nAlt+F4 : Close window\n");

    size_t nodes = 0, bytes = 0;
    vfs_get_stats(&nodes, &bytes);
    klog("[VFS] Unix FHS RamFS initialized: %u nodes, %u bytes", (unsigned)nodes, (unsigned)bytes);
}
