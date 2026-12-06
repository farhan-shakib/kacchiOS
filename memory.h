#ifndef MEMORY_H
#define MEMORY_H

#include "types.h"

#define HEAP_SIZE          (4 * 1024 * 1024)
#define STACK_AREA_SIZE    (2 * 1024 * 1024)
#define DEFAULT_STACK_SIZE (8 * 1024)
#define MIN_STACK_SIZE     1024
#define MEM_ALIGN          16
#define STACK_CANARY       0x57AC57ACu

#define OWNER_KERNEL  (-1)

typedef struct {
    uint32_t total;
    uint32_t used;
    uint32_t free;
    uint32_t largest_free;
    uint32_t free_blocks;
    uint32_t used_blocks;
    uint32_t allocs;
    uint32_t frees;
    uint32_t failures;
} mem_stats_t;

void  mem_init(void);

void* kmalloc(size_t size);
void* kmalloc_owner(size_t size, int32_t owner);
void* kcalloc(size_t count, size_t size);
int   kfree(void* ptr);
uint32_t mem_free_owner(int32_t pid);
uint32_t mem_owned_by(int32_t pid);
void* stack_alloc(size_t size, int32_t owner);
int   stack_free(void* base);
int   stack_check(void* base);
void  mem_heap_stats(mem_stats_t* st);
void  mem_stack_stats(mem_stats_t* st);
void  mem_dump(void);
uint32_t mem_heap_start(void);

#endif
