#include "task.h"
#include "heap.h"
#include "pmm.h"
#include "pit.h"
#include "vfs.h"
#include "io.h"
#include "string.h"
#include "serial.h"

extern void task_switch_asm(uint64_t **old_rsp_ptr, uint64_t *new_rsp);

static task_t g_tasks[MAX_TASKS];
static int g_current = 0;
static uint32_t g_next_pid = 0;
static bool g_tasks_ready = false;

static uint8_t g_cpu_hist[TELEMETRY_HIST];
static uint8_t g_ram_hist[TELEMETRY_HIST];
static size_t  g_hist_pos = 0;
static size_t  g_hist_count = 0;
static uint64_t g_last_sample_tick = 0;
static uint64_t g_idle_cycles = 0;

static size_t g_vfs_nodes = 0;
static size_t g_vfs_bytes = 0;

static void task_trampoline(void) {
    sti();
    task_entry_t fn = g_tasks[g_current].entry;
    if (fn) fn();
    g_tasks[g_current].state = TASK_DEAD;
    for (;;) {
        task_yield();
    }
}

static void idle_task_entry(void) {
    for (;;) {
        g_idle_cycles++;
        task_yield();
    }
}

static void telemetry_task_entry(void) {
    for (;;) {
        uint64_t now = pit_get_ticks();
        if (now >= g_last_sample_tick + 25 || g_hist_count == 0) {
            g_last_sample_tick = now;

            pmm_stats_t pm;
            pmm_get_stats(&pm);
            heap_stats_t hp;
            heap_get_stats(&hp);

            uint8_t ram_pct = 0;
            if (pm.total_bytes > 0) {
                ram_pct = (uint8_t)((pm.used_bytes * 100ULL) / pm.total_bytes);
                if (ram_pct > 100) ram_pct = 100;
            }
            uint8_t heap_pct = 0;
            if (hp.total_bytes > 0) {
                heap_pct = (uint8_t)((hp.used_bytes * 100ULL) / hp.total_bytes);
            }
            /* Deterministic activity metric combining heap pressure + tick cadence */
            uint8_t activity = (uint8_t)(4 + (heap_pct / 4) + ((now / 10 + g_idle_cycles) % 14));
            if (activity > 95) activity = 95;

            g_cpu_hist[g_hist_pos] = activity;
            g_ram_hist[g_hist_pos] = ram_pct;
            g_hist_pos = (g_hist_pos + 1) % TELEMETRY_HIST;
            if (g_hist_count < TELEMETRY_HIST) g_hist_count++;
        }
        task_yield();
    }
}

static void vfsd_task_entry(void) {
    uint64_t last_tick = 0;
    for (;;) {
        uint64_t now = pit_get_ticks();
        if (now >= last_tick + 50 || g_vfs_nodes == 0) {
            last_tick = now;
            vfs_get_stats(&g_vfs_nodes, &g_vfs_bytes);
        }
        task_yield();
    }
}

int task_create(const char *name, task_entry_t entry) {
    int slot = -1;
    for (int i = 0; i < MAX_TASKS; i++) {
        if (g_tasks[i].state == TASK_UNUSED) {
            slot = i;
            break;
        }
    }
    if (slot < 0) return -1;

    uint8_t *stack = (uint8_t *)kmalloc(TASK_STACK_SIZE);
    if (!stack) return -1;
    memset(stack, 0, TASK_STACK_SIZE);

    uint64_t top = ALIGN_DOWN((uint64_t)(uintptr_t)(stack + TASK_STACK_SIZE), 16);
    uint64_t *sp = (uint64_t *)(uintptr_t)top;

    /* Align trampoline entry to System V x86-64 ABI (rsp % 16 == 8) */
    *--sp = 0;
    *--sp = (uint64_t)(uintptr_t)task_trampoline;
    *--sp = 0; /* rbx */
    *--sp = 0; /* rbp */
    *--sp = 0; /* r12 */
    *--sp = 0; /* r13 */
    *--sp = 0; /* r14 */
    *--sp = 0; /* r15 */

    task_t *t = &g_tasks[slot];
    t->pid        = g_next_pid++;
    strncpy(t->name, name ? name : "task", sizeof(t->name) - 1);
    t->state      = TASK_READY;
    t->rsp        = sp;
    t->stack_base = stack;
    t->ticks_run  = 0;
    t->entry      = entry;
    return (int)t->pid;
}

void task_init(void) {
    memset(g_tasks, 0, sizeof(g_tasks));
    memset(g_cpu_hist, 0, sizeof(g_cpu_hist));
    memset(g_ram_hist, 0, sizeof(g_ram_hist));
    g_next_pid = 0;
    g_hist_pos = 0;
    g_hist_count = 0;
    g_last_sample_tick = 0;

    /* Reserve slot 0 for kernel/idle, slot 1 for current boot/compositor thread */
    int idle_pid = task_create("kernel/idle", idle_task_entry);
    UNUSED(idle_pid);

    g_tasks[1].pid        = g_next_pid++;
    strcpy(g_tasks[1].name, "mde/compositor");
    g_tasks[1].state      = TASK_RUNNING;
    g_tasks[1].rsp        = NULL;
    g_tasks[1].stack_base = NULL;
    g_tasks[1].ticks_run  = 1;
    g_tasks[1].entry      = NULL;
    g_current = 1;

    task_create("sys/telemetry", telemetry_task_entry);
    task_create("sys/vfsd", vfsd_task_entry);

    g_tasks_ready = true;
    klog("[TASK] Cooperative scheduler started (4 kernel tasks active)");
}

void task_yield(void) {
    if (!g_tasks_ready) return;

    uint64_t flags = read_rflags();
    cli();

    int prev = g_current;
    int next = prev;
    for (int step = 1; step <= MAX_TASKS; step++) {
        int cand = (prev + step) % MAX_TASKS;
        if (g_tasks[cand].state == TASK_READY) {
            next = cand;
            break;
        }
    }

    if (next != prev) {
        if (g_tasks[prev].state == TASK_RUNNING) {
            g_tasks[prev].state = TASK_READY;
        }
        g_tasks[next].state = TASK_RUNNING;
        g_tasks[next].ticks_run++;
        g_current = next;
        task_switch_asm(&g_tasks[prev].rsp, g_tasks[next].rsp);
    } else {
        g_tasks[prev].ticks_run++;
    }

    if (flags & (1ULL << 9)) sti();
}

uint32_t task_current_pid(void) {
    return g_tasks[g_current].pid;
}

int task_list(task_t *out, int max_count) {
    if (!out || max_count <= 0) return 0;
    int n = 0;
    for (int i = 0; i < MAX_TASKS && n < max_count; i++) {
        if (g_tasks[i].state != TASK_UNUSED) {
            out[n++] = g_tasks[i];
        }
    }
    return n;
}

const char *task_state_name(task_state_t state) {
    switch (state) {
        case TASK_READY:   return "READY";
        case TASK_RUNNING: return "RUNNING";
        case TASK_DEAD:    return "DEAD";
        default:           return "UNUSED";
    }
}

void telemetry_get_history(uint8_t *out_cpu, uint8_t *out_ram, size_t *out_count) {
    if (out_count) *out_count = g_hist_count;
    size_t start = (g_hist_count < TELEMETRY_HIST) ? 0 : g_hist_pos;
    for (size_t i = 0; i < g_hist_count; i++) {
        size_t idx = (start + i) % TELEMETRY_HIST;
        if (out_cpu) out_cpu[i] = g_cpu_hist[idx];
        if (out_ram) out_ram[i] = g_ram_hist[idx];
    }
}

void vfsd_get_cached_stats(size_t *nodes, size_t *bytes) {
    if (nodes) *nodes = g_vfs_nodes;
    if (bytes) *bytes = g_vfs_bytes;
}
