/* memory.c - Memory manager (see memory.h for the design) */
#include "memory.h"
#include "arch.h"
#include "kprintf.h"
#include "string.h"

#define MAGIC_FREE 0xF7EEB10Cu
#define MAGIC_USED 0xA110CA7Eu

/* Block header. size includes the header itself. */
typedef struct mblock {
    uint32_t       magic;
    uint32_t       size;
    int32_t        owner;     /* PID, OWNER_KERNEL, or -2 when free */
    struct mblock* next;      /* next free block (free list only)   */
} mblock_t;

#define HDR ((uint32_t)sizeof(mblock_t))    /* 16 bytes */

typedef struct {
    const char* name;
    uint32_t    start, end;
    mblock_t*   free_list;            /* sorted by address */
    int         carve_from_top;       /* stacks: take the high end of a block */
    uint32_t    allocs, frees, failures;
} pool_t;

static pool_t heap_pool;
static pool_t stack_pool;

extern char __kernel_end[];           /* from link.ld */

static inline uint32_t align_up(uint32_t v, uint32_t a) {
    return (v + a - 1) & ~(a - 1);
}

static void pool_init(pool_t* p, const char* name, uint32_t start,
                      uint32_t size, int from_top) {
    p->name = name;
    p->start = start;
    p->end = start + size;
    p->carve_from_top = from_top;
    p->allocs = p->frees = p->failures = 0;

    mblock_t* b = (mblock_t*)start;   /* one free block spanning the region */
    b->magic = MAGIC_FREE;
    b->size  = size;
    b->owner = -2;
    b->next  = NULL;
    p->free_list = b;
}

void mem_init(void) {
    uint32_t heap_start = align_up((uint32_t)__kernel_end, 4096);
    pool_init(&heap_pool, "heap", heap_start, HEAP_SIZE, 0);
    pool_init(&stack_pool, "stack", heap_start + HEAP_SIZE, STACK_AREA_SIZE, 1);
}

/* Best-fit allocator, implemented with the heap allocation code (Sejuti). */
static void* pool_alloc(pool_t* p, size_t size, int32_t owner);
static int   pool_free(pool_t* p, void* ptr);

static void pool_stats(pool_t* p, mem_stats_t* st) {
    uint32_t flags = irq_save();
    memset(st, 0, sizeof(*st));
    st->total = p->end - p->start;
    for (mblock_t* b = p->free_list; b; b = b->next) {
        st->free += b->size;
        st->free_blocks++;
        if (b->size > st->largest_free) st->largest_free = b->size;
    }
    st->used = st->total - st->free;
    st->allocs = p->allocs;
    st->frees = p->frees;
    st->failures = p->failures;
    st->used_blocks = p->allocs - p->frees;
    irq_restore(flags);
}

/* ---------------- Stack API ---------------- */

void* stack_alloc(size_t size, int32_t owner) {
    if (size < MIN_STACK_SIZE) size = MIN_STACK_SIZE;
    void* base = pool_alloc(&stack_pool, size, owner);
    if (base) *(uint32_t*)base = STACK_CANARY;    /* overflow detector */
    return base;
}

int stack_free(void* base) {
    return pool_free(&stack_pool, base);
}

int stack_check(void* base) {
    return base && *(uint32_t*)base == STACK_CANARY;
}

/* ---------------- Info ---------------- */

void mem_stack_stats(mem_stats_t* st) { pool_stats(&stack_pool, st); }
