/* memory.c - Heap Memory Manager for kacchiOS */
#include "memory.h"
#include "string.h"

extern uint32_t __kernel_end;

static uintptr_t heap_start = 0;
static mem_block_t* heap_head = NULL;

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
