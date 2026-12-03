/* memory_test.c - Test cases for the memory manager */
#include "memory_test.h"
#include "memory.h"
#include "process.h"
#include "scheduler.h"
#include "kprintf.h"
#include "string.h"

static int passed, failed;

#define CHECK(cond, ...) do {                         \
        if (cond) { passed++; kprintf("  [PASS] "); } \
        else      { failed++; kprintf("  [FAIL] "); } \
        kprintf(__VA_ARGS__); kprintf("\n");          \
    } while (0)

static volatile int stop_flag;

static void t_spin(void* arg) {            /* CPU-bound until told to stop */
    volatile uint32_t* counter = (volatile uint32_t*)arg;
    while (!stop_flag) if (counter) (*counter)++;
}

static void t_leak(void* arg) {
    (void)arg;
    kmalloc(4000); kmalloc(500); kmalloc(64);
}

static void kill_and_reap(int32_t pid) {
    proc_kill(pid);
    proc_reap(pid);
}

/* ---------------- Memory manager ---------------- */
void test_memory(void) {
    mem_stats_t before, after, s;
    passed = failed = 0;
    kprintf("\n== Memory manager ==\n");

    mem_heap_stats(&before);

    /* Heap allocation */
    char* a = kmalloc(100);
    char* b = kmalloc(200);
    CHECK(a && b && a != b, "heap allocation returns distinct blocks (%p, %p)", a, b);
    CHECK(((uint32_t)a % MEM_ALIGN) == 0 && ((uint32_t)b % MEM_ALIGN) == 0,
          "heap blocks are %d-byte aligned", MEM_ALIGN);
    memset(a, 0xAA, 100); memset(b, 0xBB, 200);
    CHECK((uint8_t)a[99] == 0xAA && (uint8_t)b[0] == 0xBB, "blocks are writable and do not overlap");
    CHECK(mem_owned_by(getpid()) >= 300, "heap blocks are tagged with owner pid %d", getpid());

    /* Heap deallocation */
    CHECK(kfree(a) == 0 && kfree(b) == 0, "kfree() releases blocks");
    kprintf("  (expected error message for the next check)\n");
    CHECK(kfree(a) == -1, "double free is detected and rejected");
    mem_heap_stats(&after);
    CHECK(after.free == before.free && after.free_blocks == before.free_blocks,
          "free space fully restored (%u bytes free, %u fragment(s))", after.free, after.free_blocks);

    /* Coalescing */
    void* x = kmalloc(64); void* y = kmalloc(64); void* z = kmalloc(64);
    kfree(x); kfree(z); kfree(y);           /* middle last: must merge both sides */
    mem_heap_stats(&s);
    CHECK(s.free_blocks == before.free_blocks && s.largest_free == before.largest_free,
          "adjacent free blocks are coalesced (largest free = %u)", s.largest_free);

    /* Best fit */
    void* big   = kmalloc(512);
    void* sep1  = kmalloc(16);
    void* small = kmalloc(128);
    void* sep2  = kmalloc(16);
    kfree(big); kfree(small);               /* holes of 512 and 128 bytes */
    void* q = kmalloc(100);
    CHECK(q == small, "best-fit picks the 128 B hole (%p) over the 512 B hole (%p) for 100 B", small, big);
    kfree(q); kfree(sep1); kfree(sep2);

    /* Allocation failure */
    CHECK(kmalloc(HEAP_SIZE * 2) == NULL, "oversized request fails cleanly (returns NULL)");
    CHECK(kmalloc(0) == NULL, "zero-byte request returns NULL");

    /* Stack allocation / deallocation */
    mem_stats_t sb, sa;
    mem_stack_stats(&sb);
    void* st = stack_alloc(4096, getpid());
    mem_stack_stats(&sa);
    CHECK(st != NULL && sa.used >= sb.used + 4096, "stack allocation (%p, 4096 B)", st);
    CHECK(stack_check(st), "stack canary is in place at the stack bottom");
    CHECK(stack_free(st) == 0, "stack deallocation");
    mem_stack_stats(&sa);
    CHECK(sa.used == sb.used, "stack region back to %u bytes used", sa.used);

    /* Process stacks are allocated on create and freed on exit */
    mem_stack_stats(&sb);
    stop_flag = 0;
    int32_t p = proc_create(t_spin, NULL, 16384, MIN_PRIO, "stk-test");
    mem_stack_stats(&sa);
    CHECK(sa.used >= sb.used + 16384, "creating a process allocates its 16 KB stack");
    kill_and_reap(p);
    mem_stack_stats(&sa);
    CHECK(sa.used == sb.used, "terminating it frees the stack");

    /* Automatic reclamation of leaked heap memory */
    mem_heap_stats(&before);
    p = proc_create(t_leak, NULL, 0, proc_get_prio(getpid()) + 1, "leak-test");
    proc_join(p);
    mem_heap_stats(&after);
    CHECK(mem_owned_by(p) == 0 && after.free == before.free,
          "heap leaked by pid %d is reclaimed when it terminates", p);
    proc_reap(p);

    kprintf("\n== Memory tests: %d passed, %d failed ==\n", passed, failed);
}
