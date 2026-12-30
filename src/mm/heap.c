#include "heap.h"
#include "pmm.h"
#include "string.h"
#include "serial.h"

#define HEAP_MAGIC 0x4D494748U /* "MIGH" */

typedef struct heap_block {
    uint32_t           magic;
    uint32_t           is_free;
    size_t             size;
    struct heap_block *prev;
    struct heap_block *next;
} heap_block_t;

static heap_block_t *g_head = NULL;
static size_t g_pool_size = 0;

bool heap_init(void) {
    pmm_stats_t st;
    pmm_get_stats(&st);

    size_t target = (st.free_bytes >= 48ULL * 1024ULL * 1024ULL)
                    ? (16ULL * 1024ULL * 1024ULL)
                    : (8ULL * 1024ULL * 1024ULL);

    uint64_t phys = pmm_alloc_contiguous(target / PAGE_SIZE);
    if (!phys) {
        target = 4ULL * 1024ULL * 1024ULL;
        phys = pmm_alloc_contiguous(target / PAGE_SIZE);
    }
    if (!phys) {
        klog("[MM] Heap initialization FAILED: out of contiguous physical memory");
        return false;
    }

    g_pool_size = target;
    g_head = (heap_block_t *)(uintptr_t)phys;
    g_head->magic   = HEAP_MAGIC;
    g_head->is_free = 1;
    g_head->size    = target - sizeof(heap_block_t);
    g_head->prev    = NULL;
    g_head->next    = NULL;

    klog("[MM] Kernel heap initialized: base=0x%llx size=%llu MiB",
         (unsigned long long)phys,
         (unsigned long long)(target / (1024ULL * 1024ULL)));
    return true;
}

void *kmalloc(size_t size) {
    if (size == 0 || !g_head) return NULL;
    size = ALIGN_UP(size, 16);

    heap_block_t *cur = g_head;
    while (cur) {
        if (cur->magic != HEAP_MAGIC) {
            klog("[MM] Heap corruption detected at %p", cur);
            return NULL;
        }
        if (cur->is_free && cur->size >= size) {
            /* Split block if remainder can hold a header + 32 bytes */
            if (cur->size >= size + sizeof(heap_block_t) + 32) {
                heap_block_t *rem = (heap_block_t *)((uint8_t *)cur + sizeof(heap_block_t) + size);
                rem->magic   = HEAP_MAGIC;
                rem->is_free = 1;
                rem->size    = cur->size - size - sizeof(heap_block_t);
                rem->prev    = cur;
                rem->next    = cur->next;
                if (cur->next) cur->next->prev = rem;
                cur->next = rem;
                cur->size = size;
            }
            cur->is_free = 0;
            return (void *)((uint8_t *)cur + sizeof(heap_block_t));
        }
        cur = cur->next;
    }
    return NULL;
}

void *kcalloc(size_t count, size_t size) {
    if (count != 0 && size > UINT64_MAX / count) return NULL;
    size_t total = count * size;
    void *ptr = kmalloc(total);
    if (ptr) memset(ptr, 0, total);
    return ptr;
}

void kfree(void *ptr) {
    if (!ptr) return;
    heap_block_t *blk = (heap_block_t *)((uint8_t *)ptr - sizeof(heap_block_t));
    if (blk->magic != HEAP_MAGIC) {
        klog("[MM] kfree invalid magic at %p", ptr);
        return;
    }
    if (blk->is_free) return;
    blk->is_free = 1;

    /* Forward coalesce */
    if (blk->next && blk->next->magic == HEAP_MAGIC && blk->next->is_free) {
        heap_block_t *nxt = blk->next;
        blk->size += sizeof(heap_block_t) + nxt->size;
        blk->next = nxt->next;
        if (nxt->next) nxt->next->prev = blk;
        nxt->magic = 0;
    }

    /* Backward coalesce */
    if (blk->prev && blk->prev->magic == HEAP_MAGIC && blk->prev->is_free) {
        heap_block_t *prv = blk->prev;
        prv->size += sizeof(heap_block_t) + blk->size;
        prv->next = blk->next;
        if (blk->next) blk->next->prev = prv;
        blk->magic = 0;
    }
}

void *krealloc(void *ptr, size_t new_size) {
    if (!ptr) return kmalloc(new_size);
    if (new_size == 0) {
        kfree(ptr);
        return NULL;
    }
    heap_block_t *blk = (heap_block_t *)((uint8_t *)ptr - sizeof(heap_block_t));
    if (blk->magic != HEAP_MAGIC) return NULL;
    size_t aligned = ALIGN_UP(new_size, 16);
    if (blk->size >= aligned) return ptr;

    void *np = kmalloc(aligned);
    if (!np) return NULL;
    memcpy(np, ptr, blk->size);
    kfree(ptr);
    return np;
}

void heap_get_stats(heap_stats_t *out) {
    if (!out) return;
    out->total_bytes = g_pool_size;
    out->used_bytes  = 0;
    out->free_bytes  = 0;
    out->block_count = 0;

    heap_block_t *cur = g_head;
    while (cur && cur->magic == HEAP_MAGIC) {
        out->block_count++;
        if (cur->is_free) {
            out->free_bytes += cur->size;
        } else {
            out->used_bytes += cur->size + sizeof(heap_block_t);
        }
        cur = cur->next;
    }
}
