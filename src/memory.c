/* memory.c - Heap Memory Manager for kacchiOS */
#include "memory.h"
#include "serial.h"
#include "string.h"

extern uint32_t __kernel_end;

static uintptr_t heap_start = 0;
static mem_block_t* heap_head = NULL;
static uint32_t alloc_count = 0;
static uint32_t free_count = 0;

/* Bitmap-managed kernel stack pool (page-aligned in BSS) */
#define KSTACK_BITMAP_WORDS ((KSTACK_POOL_COUNT + 31) / 32)
static uint8_t stack_pool[KSTACK_POOL_COUNT][KSTACK_SIZE] __attribute__((aligned(4096)));
static uint32_t stack_bitmap[KSTACK_BITMAP_WORDS];

static uint32_t align_up(uint32_t val, uint32_t align) {
    return (val + align - 1) & ~(align - 1);
}

/* =========================================================================
 * Mugdho: Heap Initialization & Best-Fit Allocator with Block Splitting
 * ========================================================================= */

void mem_init(void) {
    uintptr_t kernel_end_addr = (uintptr_t)&__kernel_end;
    heap_start = align_up(kernel_end_addr, 4096);

    heap_head = (mem_block_t*)heap_start;
    heap_head->magic = MEM_BLOCK_MAGIC;
    heap_head->size = HEAP_SIZE - sizeof(mem_block_t);
    heap_head->is_free = true;
    heap_head->next = NULL;
    heap_head->prev = NULL;

    alloc_count = 0;
    free_count = 0;
    memset(stack_bitmap, 0, sizeof(stack_bitmap));
}

static void split_block(mem_block_t* block, uint32_t needed_size) {
    uint32_t min_split_size = sizeof(mem_block_t) + 16;
    if (block->size < needed_size + min_split_size) {
        return;
    }

    mem_block_t* new_block = (mem_block_t*)((uintptr_t)block + sizeof(mem_block_t) + needed_size);
    new_block->magic = MEM_BLOCK_MAGIC;
    new_block->size = block->size - needed_size - sizeof(mem_block_t);
    new_block->is_free = true;
    new_block->next = block->next;
    new_block->prev = block;

    if (block->next != NULL) {
        block->next->prev = new_block;
    }
    block->next = new_block;
    block->size = needed_size;
}

void* kmalloc(size_t size) {
    if (size == 0 || heap_head == NULL) {
        return NULL;
    }

    uint32_t aligned_size = align_up((uint32_t)size, 8);
    mem_block_t* best = NULL;
    mem_block_t* curr = heap_head;

    /* Best-Fit search minimizes external fragmentation */
    while (curr != NULL) {
        if (curr->magic == MEM_BLOCK_MAGIC && curr->is_free && curr->size >= aligned_size) {
            if (best == NULL || curr->size < best->size) {
                best = curr;
                if (best->size == aligned_size) {
                    break;
                }
            }
        }
        curr = curr->next;
    }

    if (best == NULL) {
        return NULL;
    }

    split_block(best, aligned_size);
    best->is_free = false;
    alloc_count++;
    return (void*)((uintptr_t)best + sizeof(mem_block_t));
}

void* kcalloc(size_t num, size_t size) {
    uint32_t total = (uint32_t)num * (uint32_t)size;
    void* ptr = kmalloc(total);
    if (ptr != NULL) {
        memset(ptr, 0, total);
    }
    return ptr;
}

/* =========================================================================
 * Digbijoy: Block Coalescing, kfree, Bitmap Stack Pool, and Memory Stats
 * ========================================================================= */

static mem_block_t* coalesce_blocks(mem_block_t* block) {
    if (block == NULL || block->magic != MEM_BLOCK_MAGIC) {
        return NULL;
    }

    /* Merge with adjacent free blocks ahead */
    while (block->next != NULL &&
           block->next->magic == MEM_BLOCK_MAGIC &&
           block->next->is_free) {
        mem_block_t* next_blk = block->next;
        if ((uintptr_t)next_blk != (uintptr_t)block + sizeof(mem_block_t) + block->size) {
            break;
        }
        block->size += sizeof(mem_block_t) + next_blk->size;
        block->next = next_blk->next;
        if (next_blk->next != NULL) {
            next_blk->next->prev = block;
        }
        next_blk->magic = 0;
    }

    /* Merge with adjacent free blocks behind */
    while (block->prev != NULL &&
           block->prev->magic == MEM_BLOCK_MAGIC &&
           block->prev->is_free) {
        mem_block_t* prev_blk = block->prev;
        if ((uintptr_t)block != (uintptr_t)prev_blk + sizeof(mem_block_t) + prev_blk->size) {
            break;
        }
        prev_blk->size += sizeof(mem_block_t) + block->size;
        prev_blk->next = block->next;
        if (block->next != NULL) {
            block->next->prev = prev_blk;
        }
        block->magic = 0;
        block = prev_blk;
    }

    return block;
}

void kfree(void* ptr) {
    if (ptr == NULL || heap_head == NULL) {
        return;
    }

    uintptr_t ptr_addr = (uintptr_t)ptr;
    if (ptr_addr < heap_start + sizeof(mem_block_t) || ptr_addr >= heap_start + HEAP_SIZE) {
        return;
    }

    uintptr_t block_addr = ptr_addr - sizeof(mem_block_t);
    mem_block_t* block = (mem_block_t*)block_addr;
    if (block->magic != MEM_BLOCK_MAGIC || block->is_free) {
        return;
    }

    block->is_free = true;
    free_count++;
    coalesce_blocks(block);
}

void* kstack_alloc(void) {
    for (uint32_t i = 0; i < KSTACK_POOL_COUNT; i++) {
        uint32_t word = i / 32;
        uint32_t bit = i % 32;
        if (!(stack_bitmap[word] & (1U << bit))) {
            stack_bitmap[word] |= (1U << bit);
            void* stack = (void*)stack_pool[i];
            memset(stack, 0, KSTACK_SIZE);
            return stack;
        }
    }
    return NULL;
}

void kstack_free(void* ptr) {
    if (ptr == NULL) {
        return;
    }

    uintptr_t base = (uintptr_t)stack_pool;
    uintptr_t addr = (uintptr_t)ptr;
    uintptr_t pool_bytes = (uintptr_t)KSTACK_POOL_COUNT * (uintptr_t)KSTACK_SIZE;

    if (addr < base || addr >= base + pool_bytes) {
        return;
    }

    uintptr_t offset = addr - base;
    if ((offset % KSTACK_SIZE) != 0) {
        return;
    }

    uint32_t idx = (uint32_t)(offset / KSTACK_SIZE);
    uint32_t word = idx / 32;
    uint32_t bit = idx % 32;

    if (!(stack_bitmap[word] & (1U << bit))) {
        return;
    }

    stack_bitmap[word] &= ~(1U << bit);
}

void mem_get_stats(mem_stats_t* stats) {
    if (stats == NULL) {
        return;
    }

    memset(stats, 0, sizeof(mem_stats_t));
    stats->total_heap = (heap_head != NULL) ? HEAP_SIZE : 0;

    mem_block_t* curr = heap_head;
    while (curr != NULL && curr->magic == MEM_BLOCK_MAGIC) {
        stats->total_blocks++;
        stats->metadata_bytes += sizeof(mem_block_t);

        if (curr->is_free) {
            stats->free_blocks++;
            stats->free_heap += curr->size;
            if (curr->size > stats->largest_free_block) {
                stats->largest_free_block = curr->size;
            }
        } else {
            stats->used_blocks++;
            stats->used_heap += curr->size;
        }
        curr = curr->next;
    }

    stats->alloc_count = alloc_count;
    stats->free_count = free_count;
    stats->total_stacks = KSTACK_POOL_COUNT;

    for (uint32_t i = 0; i < KSTACK_POOL_COUNT; i++) {
        uint32_t word = i / 32;
        uint32_t bit = i % 32;
        if (stack_bitmap[word] & (1U << bit)) {
            stats->used_stacks++;
        }
    }
    stats->free_stacks = stats->total_stacks - stats->used_stacks;
}

void mem_print_stats(void) {
    mem_stats_t stats;
    mem_get_stats(&stats);

    serial_puts("=== Memory Statistics ===\n");
    serial_puts("Heap base:     ");
    serial_put_hex((uint32_t)heap_start);
    serial_puts("\n");

    serial_puts("Total heap:    ");
    serial_put_dec(stats.total_heap);
    serial_puts(" bytes\n");

    serial_puts("Used heap:     ");
    serial_put_dec(stats.used_heap);
    serial_puts(" bytes\n");

    serial_puts("Free heap:     ");
    serial_put_dec(stats.free_heap);
    serial_puts(" bytes\n");

    serial_puts("Metadata:      ");
    serial_put_dec(stats.metadata_bytes);
    serial_puts(" bytes\n");

    serial_puts("Blocks:        ");
    serial_put_dec(stats.total_blocks);
    serial_puts(" total (");
    serial_put_dec(stats.used_blocks);
    serial_puts(" used, ");
    serial_put_dec(stats.free_blocks);
    serial_puts(" free)\n");

    serial_puts("Largest free:  ");
    serial_put_dec(stats.largest_free_block);
    serial_puts(" bytes\n");

    serial_puts("Allocs/Frees:  ");
    serial_put_dec(stats.alloc_count);
    serial_puts(" / ");
    serial_put_dec(stats.free_count);
    serial_puts("\n");

    serial_puts("Stack pool:    ");
    serial_put_dec(stats.used_stacks);
    serial_puts(" / ");
    serial_put_dec(stats.total_stacks);
    serial_puts(" used (");
    serial_put_dec(KSTACK_SIZE);
    serial_puts(" bytes each)\n");
}
