/* memory.h - Memory Manager (Heap Allocator) */
#ifndef MEMORY_H
#define MEMORY_H

#include "types.h"

#define HEAP_SIZE           (4 * 1024 * 1024)  /* 4 MB kernel/process heap */
#define MEM_BLOCK_MAGIC     0xCAFEBABE

#define KSTACK_SIZE         4096               /* 4 KB per kernel/process stack */
#define KSTACK_POOL_COUNT   64                 /* 64 stacks (256 KB total pool) */

typedef struct mem_block {
    uint32_t magic;
    uint32_t size;
    bool is_free;
    struct mem_block* next;
    struct mem_block* prev;
} mem_block_t;

typedef struct mem_stats {
    uint32_t total_heap;
    uint32_t used_heap;
    uint32_t free_heap;
    uint32_t metadata_bytes;
    uint32_t total_blocks;
    uint32_t used_blocks;
    uint32_t free_blocks;
    uint32_t largest_free_block;
    uint32_t alloc_count;
    uint32_t free_count;
    uint32_t total_stacks;
    uint32_t used_stacks;
    uint32_t free_stacks;
} mem_stats_t;

/* Mugdho: Heap initialization and Best-Fit allocation with block splitting */
void mem_init(void);
void* kmalloc(size_t size);
void* kcalloc(size_t num, size_t size);

/* Digbijoy: Deallocation with coalescing, bitmap stack pool, and memory stats */
void kfree(void* ptr);
void* kstack_alloc(void);
void kstack_free(void* ptr);
void mem_get_stats(mem_stats_t* stats);
void mem_print_stats(void);

#endif
