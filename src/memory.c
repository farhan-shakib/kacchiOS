/* memory.c - Memory manager (see memory.h for the design) */
#include "memory.h"
#include "arch.h"
#include "kprintf.h"
#include "string.h"
#include "scheduler.h"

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

uint32_t mem_heap_start(void) { return heap_pool.start; }

/*
 * Best-fit allocation: scan the whole free list and use the smallest block
 * that is large enough. This keeps big blocks intact for big requests and
 * reduces external fragmentation compared with first-fit.
 */
static void* pool_alloc(pool_t* p, size_t size, int32_t owner) {
    if (size == 0) return NULL;
    uint32_t need = align_up((uint32_t)size, MEM_ALIGN) + HDR;
    if (need < size) return NULL;                       /* overflow */

    uint32_t flags = irq_save();

    mblock_t *best = NULL, *best_prev = NULL, *prev = NULL;
    for (mblock_t* b = p->free_list; b; prev = b, b = b->next) {
        if (b->size >= need && (!best || b->size < best->size)) {
            best = b;
            best_prev = prev;
            if (b->size == need) break;                 /* perfect fit */
        }
    }

    if (!best) {
        p->failures++;
        irq_restore(flags);
        return NULL;
    }

    mblock_t* used;
    uint32_t remainder = best->size - need;

    if (remainder >= HDR + MEM_ALIGN) {
        if (p->carve_from_top) {
            /* Keep the low part free (stays in the list), hand out the top. */
            best->size = remainder;
            used = (mblock_t*)((uint32_t)best + remainder);
        } else {
            /* Hand out the low part, the tail becomes a new free block. */
            mblock_t* rest = (mblock_t*)((uint32_t)best + need);
            rest->magic = MAGIC_FREE;
            rest->size  = remainder;
            rest->owner = -2;
            rest->next  = best->next;
            if (best_prev) best_prev->next = rest; else p->free_list = rest;
            used = best;
        }
    } else {
        /* Too small to split: give away the whole block. */
        need = best->size;
        if (best_prev) best_prev->next = best->next; else p->free_list = best->next;
        used = best;
    }

    used->magic = MAGIC_USED;
    used->size  = need;
    used->owner = owner;
    used->next  = NULL;
    p->allocs++;

    irq_restore(flags);
    return (void*)((uint32_t)used + HDR);
}

/* Free a block and merge it with adjacent free neighbours. */
static int pool_free(pool_t* p, void* ptr) {
    if (!ptr) return -1;
    mblock_t* b = (mblock_t*)((uint32_t)ptr - HDR);

    uint32_t flags = irq_save();

    if ((uint32_t)b < p->start || (uint32_t)b >= p->end || b->magic != MAGIC_USED) {
        irq_restore(flags);
        kprintf("[mem] %s: invalid or double free of %p\n", p->name, ptr);
        return -1;
    }

    b->magic = MAGIC_FREE;
    b->owner = -2;

    /* Find insertion point in the address-sorted free list. */
    mblock_t *prev = NULL, *cur = p->free_list;
    while (cur && cur < b) { prev = cur; cur = cur->next; }

    b->next = cur;
    if (prev) prev->next = b; else p->free_list = b;

    /* Coalesce with the following block. */
    if (cur && (uint32_t)b + b->size == (uint32_t)cur) {
        b->size += cur->size;
        b->next  = cur->next;
        cur->magic = 0;
    }
    /* Coalesce with the preceding block. */
    if (prev && (uint32_t)prev + prev->size == (uint32_t)b) {
        prev->size += b->size;
        prev->next  = b->next;
        b->magic = 0;
    }

    p->frees++;
    irq_restore(flags);
    return 0;
}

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

/* ---------------- Heap API ---------------- */

void* kmalloc_owner(size_t size, int32_t owner) {
    return pool_alloc(&heap_pool, size, owner);
}

void* kmalloc(size_t size) {
    return pool_alloc(&heap_pool, size, sched_current_pid());
}

void* kcalloc(size_t count, size_t size) {
    if (size && count > 0xFFFFFFFFu / size) return NULL;
    void* p = kmalloc(count * size);
    if (p) memset(p, 0, count * size);
    return p;
}

int kfree(void* ptr) {
    return pool_free(&heap_pool, ptr);
}

/*
 * Walk the heap physically (block by block, using each header's size) and
 * free everything the given process still owns. Called when a process
 * terminates so leaked memory is never lost.
 */
uint32_t mem_free_owner(int32_t pid) {
    uint32_t freed = 0;
    uint32_t flags = irq_save();
    uint32_t addr = heap_pool.start;
    while (addr < heap_pool.end) {
        mblock_t* b = (mblock_t*)addr;
        uint32_t next = addr + b->size;      /* read before freeing/merging */
        if (b->magic == MAGIC_USED && b->owner == pid) {
            freed += b->size;
            pool_free(&heap_pool, (void*)(addr + HDR));
        }
        if (b->size == 0) break;             /* corrupted header guard */
        addr = next;
    }
    irq_restore(flags);
    return freed;
}

uint32_t mem_owned_by(int32_t pid) {
    uint32_t total = 0;
    uint32_t flags = irq_save();
    uint32_t addr = heap_pool.start;
    while (addr < heap_pool.end) {
        mblock_t* b = (mblock_t*)addr;
        if (b->size == 0) break;
        if (b->magic == MAGIC_USED && b->owner == pid) total += b->size - HDR;
        addr += b->size;
    }
    irq_restore(flags);
    return total;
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

void mem_heap_stats(mem_stats_t* st)  { pool_stats(&heap_pool, st); }
void mem_stack_stats(mem_stats_t* st) { pool_stats(&stack_pool, st); }

static void pool_dump(pool_t* p) {
    kprintf("  %s region %p - %p\n", p->name, p->start, p->end);
    uint32_t addr = p->start;
    int shown = 0;
    while (addr < p->end && shown < 40) {
        mblock_t* b = (mblock_t*)addr;
        if (b->size == 0) { kprintf("    !! corrupted header at %p\n", addr); break; }
        if (b->magic == MAGIC_USED) {
            if (b->owner == OWNER_KERNEL)
                kprintf("    %p  %8u bytes  USED  owner=kernel\n", addr, b->size);
            else
                kprintf("    %p  %8u bytes  USED  owner=pid %d\n", addr, b->size, b->owner);
        } else {
            kprintf("    %p  %8u bytes  free\n", addr, b->size);
        }
        addr += b->size;
        shown++;
    }
    if (addr < p->end) kprintf("    ... (more blocks)\n");
}

void mem_dump(void) {
    pool_dump(&heap_pool);
    pool_dump(&stack_pool);
}
