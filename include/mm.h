#ifndef MEHTA_MM_H
#define MEHTA_MM_H

#include "types.h"

#define KERNEL_HEAP_SIZE (256 * 1024)

typedef struct mem_stats {
    size_t total_bytes;
    size_t used_bytes;
    size_t free_bytes;
    size_t block_count;
    size_t active_allocs;
    size_t total_allocs;
    size_t total_frees;
    size_t invalid_frees;
} mem_stats_t;

void  mm_init(void);
void  mm_init_buffer(void *buffer, size_t size);
void *kmalloc(size_t size);
bool  kfree(void *ptr);
void  mm_get_stats(mem_stats_t *out);

#endif
