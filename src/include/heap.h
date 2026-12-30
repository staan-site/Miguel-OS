#ifndef MIGUEL_HEAP_H
#define MIGUEL_HEAP_H

#include "types.h"

typedef struct {
    size_t total_bytes;
    size_t used_bytes;
    size_t free_bytes;
    size_t block_count;
} heap_stats_t;

bool  heap_init(void);
void *kmalloc(size_t size);
void *kcalloc(size_t count, size_t size);
void *krealloc(void *ptr, size_t new_size);
void  kfree(void *ptr);
void  heap_get_stats(heap_stats_t *out);

#endif /* MIGUEL_HEAP_H */
