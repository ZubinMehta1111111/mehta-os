#include "mm.h"
#include "kstring.h"

#define BLOCK_MAGIC 0x5841564Du /* 'XAVM' */
#define ALIGN_UP(x) (((x) + (sizeof(uintptr_t) - 1)) & ~(sizeof(uintptr_t) - 1))

typedef struct heap_block {
    uint32_t           magic;
    size_t             size;
    uint32_t           is_free;
    struct heap_block *next;
    struct heap_block *prev;
} heap_block_t;

static uint8_t       g_default_heap[KERNEL_HEAP_SIZE] __attribute__((aligned(16)));
static uint8_t      *g_heap_start = NULL;
static size_t        g_heap_size  = 0;
static heap_block_t *g_head       = NULL;

static size_t g_active_allocs = 0;
static size_t g_total_allocs  = 0;
static size_t g_total_frees   = 0;
static size_t g_invalid_frees = 0;

void mm_init_buffer(void *buffer, size_t size) {
    if (!buffer || size <= sizeof(heap_block_t) + 16) {
        g_heap_start = NULL;
        g_heap_size  = 0;
        g_head       = NULL;
        return;
    }

    uintptr_t start = ALIGN_UP((uintptr_t)buffer);
    size_t lost = (size_t)(start - (uintptr_t)buffer);
    if (lost >= size || size - lost <= sizeof(heap_block_t) + 16) {
        g_heap_start = NULL;
        g_heap_size  = 0;
        g_head       = NULL;
        return;
    }

    g_heap_start = (uint8_t *)start;
    g_heap_size  = size - lost;

    g_head = (heap_block_t *)g_heap_start;
    g_head->magic   = BLOCK_MAGIC;
    g_head->size    = g_heap_size - sizeof(heap_block_t);
    g_head->is_free = 1;
    g_head->next    = NULL;
    g_head->prev    = NULL;

    g_active_allocs = 0;
    g_total_allocs  = 0;
    g_total_frees   = 0;
    g_invalid_frees = 0;
}

void mm_init(void) {
    mm_init_buffer(g_default_heap, sizeof(g_default_heap));
}

void *kmalloc(size_t size) {
    if (!g_head || size == 0) return NULL;

    size_t aligned = ALIGN_UP(size);
    if (aligned < size || aligned > g_heap_size) return NULL; /* overflow/OOM guard */

    heap_block_t *curr = g_head;
    while (curr) {
        if (curr->magic != BLOCK_MAGIC) return NULL;
        if (curr->is_free && curr->size >= aligned) {
            /* Split block if remaining space holds a header + at least 16 bytes */
            if (curr->size >= aligned + sizeof(heap_block_t) + 16) {
                uint8_t *split_addr = (uint8_t *)curr + sizeof(heap_block_t) + aligned;
                heap_block_t *next_blk = (heap_block_t *)split_addr;
                next_blk->magic   = BLOCK_MAGIC;
                next_blk->size    = curr->size - aligned - sizeof(heap_block_t);
                next_blk->is_free = 1;
                next_blk->next    = curr->next;
                next_blk->prev    = curr;
                if (curr->next) {
                    curr->next->prev = next_blk;
                }
                curr->next = next_blk;
                curr->size = aligned;
            }
            curr->is_free = 0;
            g_active_allocs++;
            g_total_allocs++;
            return (void *)((uint8_t *)curr + sizeof(heap_block_t));
        }
        curr = curr->next;
    }
    return NULL;
}

static bool ptr_in_heap(const void *ptr) {
    if (!g_heap_start || !ptr) return false;
    uintptr_t p = (uintptr_t)ptr;
    uintptr_t lo = (uintptr_t)g_heap_start + sizeof(heap_block_t);
    uintptr_t hi = (uintptr_t)g_heap_start + g_heap_size;
    return (p >= lo && p < hi);
}

bool kfree(void *ptr) {
    if (!ptr || !g_head || !ptr_in_heap(ptr)) {
        g_invalid_frees++;
        return false;
    }

    /* Walk list to verify ptr is a genuine block payload (prevents forged/interior pointers) */
    heap_block_t *target = (heap_block_t *)((uint8_t *)ptr - sizeof(heap_block_t));
    heap_block_t *curr = g_head;
    bool found = false;
    while (curr) {
        if (curr->magic != BLOCK_MAGIC) {
            g_invalid_frees++;
            return false;
        }
        if (curr == target) {
            found = true;
            break;
        }
        curr = curr->next;
    }

    if (!found || target->is_free) {
        /* Double-free or invalid interior pointer */
        g_invalid_frees++;
        return false;
    }

    target->is_free = 1;
    if (g_active_allocs > 0) g_active_allocs--;
    g_total_frees++;

    /* Coalesce with next block if free */
    if (target->next && target->next->magic == BLOCK_MAGIC && target->next->is_free) {
        heap_block_t *nxt = target->next;
        target->size += sizeof(heap_block_t) + nxt->size;
        target->next = nxt->next;
        if (nxt->next) {
            nxt->next->prev = target;
        }
        nxt->magic = 0;
    }

    /* Coalesce with previous block if free */
    if (target->prev && target->prev->magic == BLOCK_MAGIC && target->prev->is_free) {
        heap_block_t *prv = target->prev;
        prv->size += sizeof(heap_block_t) + target->size;
        prv->next = target->next;
        if (target->next) {
            target->next->prev = prv;
        }
        target->magic = 0;
    }

    return true;
}

void mm_get_stats(mem_stats_t *out) {
    if (!out) return;
    kmemset(out, 0, sizeof(*out));
    out->total_bytes   = g_heap_size;
    out->active_allocs = g_active_allocs;
    out->total_allocs  = g_total_allocs;
    out->total_frees   = g_total_frees;
    out->invalid_frees = g_invalid_frees;

    heap_block_t *curr = g_head;
    while (curr && curr->magic == BLOCK_MAGIC) {
        out->block_count++;
        if (curr->is_free) {
            out->free_bytes += curr->size;
        } else {
            out->used_bytes += curr->size + sizeof(heap_block_t);
        }
        curr = curr->next;
    }
}
