/* memory.h - Memory manager: kernel heap + process stacks
 *
 * Physical memory after the kernel image is split into two regions:
 *
 *   __kernel_end
 *   +----------------------+
 *   |  HEAP  (HEAP_SIZE)   |  kmalloc / kfree     - grows upward
 *   +----------------------+
 *   |  STACKS (STACK_AREA) |  stack_alloc / free  - carved from the top down
 *   +----------------------+
 *
 * Both regions are managed by the same allocator:
 *   - every block (free or used) starts with a 16-byte header
 *   - free blocks sit on an address-sorted free list
 *   - allocation is BEST-FIT with block splitting
 *   - freeing coalesces with both neighbours immediately
 *   - every used block records the PID that owns it, so all memory of a
 *     process can be reclaimed automatically when it terminates
 */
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
    uint32_t total;          /* bytes in the region                    */
    uint32_t used;           /* bytes in used blocks (incl. headers)   */
    uint32_t free;           /* bytes in free blocks                   */
    uint32_t largest_free;   /* biggest single free block              */
    uint32_t free_blocks;    /* number of free fragments               */
    uint32_t used_blocks;    /* number of live allocations             */
    uint32_t allocs;         /* total successful allocations           */
    uint32_t frees;          /* total frees                            */
    uint32_t failures;       /* allocations that could not be served   */
} mem_stats_t;

void  mem_init(void);

/* ---- Heap ---- */
void* kmalloc(size_t size);                 /* owned by the calling process */
void* kmalloc_owner(size_t size, int32_t owner);
void* kcalloc(size_t count, size_t size);   /* zero-filled */
int   kfree(void* ptr);                     /* 0 on success, -1 on bad pointer */
uint32_t mem_free_owner(int32_t pid);       /* free every heap block of pid; returns bytes freed */
uint32_t mem_owned_by(int32_t pid);         /* heap bytes currently held by pid */

/* ---- Stacks ---- */
void* stack_alloc(size_t size, int32_t owner);  /* returns the LOWEST address of the stack */
int   stack_free(void* base);
int   stack_check(void* base);                  /* 1 if canary intact, 0 if overflowed */

/* ---- Info ---- */
void  mem_heap_stats(mem_stats_t* st);
void  mem_stack_stats(mem_stats_t* st);
void  mem_dump(void);                       /* print both regions block by block */
uint32_t mem_heap_start(void);

#endif
