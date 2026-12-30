#ifndef MIGUEL_TASK_H
#define MIGUEL_TASK_H

#include "types.h"

#define MAX_TASKS        16
#define TASK_STACK_SIZE  16384
#define TELEMETRY_HIST   60

typedef enum {
    TASK_UNUSED = 0,
    TASK_READY,
    TASK_RUNNING,
    TASK_DEAD
} task_state_t;

typedef void (*task_entry_t)(void);

typedef struct {
    uint32_t     pid;
    char         name[32];
    task_state_t state;
    uint64_t    *rsp;
    uint8_t     *stack_base;
    uint64_t     ticks_run;
    task_entry_t entry;
} task_t;

void     task_init(void);
int      task_create(const char *name, task_entry_t entry);
void     task_yield(void);
uint32_t task_current_pid(void);
int      task_list(task_t *out, int max_count);
const char *task_state_name(task_state_t state);

void     telemetry_get_history(uint8_t *out_cpu, uint8_t *out_ram, size_t *out_count);
void     vfsd_get_cached_stats(size_t *nodes, size_t *bytes);

#endif /* MIGUEL_TASK_H */
