/* memory.h - Memory Manager (Heap Allocator) */
#ifndef MEMORY_H
#define MEMORY_H

#include "types.h"

#define HEAP_SIZE           (4 * 1024 * 1024)  /* 4 MB kernel/process heap */
#define MEM_BLOCK_MAGIC     0xCAFEBABE

typedef struct mem_block {
    uint32_t magic;
    uint32_t size;
    bool is_free;
    struct mem_block* next;
    struct mem_block* prev;
} mem_block_t;

/* Mugdho: Heap initialization and Best-Fit allocation with block splitting */
void mem_init(void);
void* kmalloc(size_t size);
void* kcalloc(size_t num, size_t size);

#endif
