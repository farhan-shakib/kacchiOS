
#ifndef MEMORY_H
#define MEMORY_H

#include "types.h"

#define HEAP_SIZE          (4 * 1024 * 1024)   /* 4 MB kernel/process heap  */
#define STACK_AREA_SIZE    (2 * 1024 * 1024)   /* 2 MB for process stacks   */
#define DEFAULT_STACK_SIZE (8 * 1024)          /* 8 KB per process          */
#define MIN_STACK_SIZE     1024
#define MEM_ALIGN          16                  /* all blocks 16-byte aligned */
#define STACK_CANARY       0x57AC57ACu         /* written at the stack bottom */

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

/* ---- Heap ---- */
void* kmalloc(size_t size);                 /* owned by the calling process */
void* kmalloc_owner(size_t size, int32_t owner);
void* kcalloc(size_t count, size_t size);   /* zero-filled */
int   kfree(void* ptr);                     /* 0 on success, -1 on bad pointer */
uint32_t mem_free_owner(int32_t pid);      
uint32_t mem_owned_by(int32_t pid);         
/* ---- Stacks ---- */
void* stack_alloc(size_t size, int32_t owner);  
int   stack_free(void* base);
int   stack_check(void* base);                  
/* ---- Info ---- */
void  mem_heap_stats(mem_stats_t* st);
void  mem_stack_stats(mem_stats_t* st);
void  mem_dump(void);                      
uint32_t mem_heap_start(void);

#endif
