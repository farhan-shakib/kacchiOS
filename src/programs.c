/* programs.c - Demo programs and the automated self-test suite */
#include "programs.h"
#include "process.h"
#include "scheduler.h"
#include "memory.h"
#include "ipc.h"
#include "arch.h"
#include "kprintf.h"
#include "string.h"

/* ================================================================== */
/* Demo programs (start them from the shell with:  run <name> [prio]) */
/* ================================================================== */

static void prog_counter(void* arg) {
    (void)arg;
    for (int i = 1; i <= 5; i++) {
        kprintf("[counter pid %d] count %d/5\n", getpid(), i);
        proc_sleep(50);                         /* 0.5 s -> SLEEPING state */
    }
    kprintf("[counter pid %d] done, exiting\n", getpid());
}

/* CPU-bound: never sleeps, so only the timer can take the CPU away. */
static void prog_hog(void* arg) {
    (void)arg;
    int32_t me = getpid();
    uint32_t last = 0;
    while (proc_get_cputime(me) < 100) {        /* about 1 s of CPU */
        uint32_t t = proc_get_cputime(me);
        if (t / 20 != last / 20) {
            kprintf("[hog pid %d prio %d] cpu=%u ticks, uptime=%u\n",
                    me, proc_get_prio(me), t, timer_ticks());
        }
        last = t;
    }
    kprintf("[hog pid %d] finished\n", me);
}

/* Allocates heap memory and exits WITHOUT freeing it; the process
 * manager reclaims it on termination. */
static void prog_leaker(void* arg) {
    (void)arg;
    void* a = kmalloc(1000);
    void* b = kmalloc(2000);
    void* c = kmalloc(3000);
    kprintf("[leaker pid %d] allocated %p %p %p (%u bytes owned), not freeing\n",
            getpid(), a, b, c, mem_owned_by(getpid()));
    proc_sleep(20);
}

/* Prints every message it receives; message 0 makes it exit. */
static void prog_echo(void* arg) {
    (void)arg;
    kprintf("[echo pid %d] waiting for messages (send 0 to stop)\n", getpid());
    for (;;) {
        int32_t from;
        uint32_t m = ipc_receive(&from);        /* WAITING until a message */
        kprintf("[echo pid %d] received %u from pid %d\n", getpid(), m, from);
        if (m == 0) break;
    }
    kprintf("[echo pid %d] exiting\n", getpid());
}

static void prog_sleeper(void* arg) {
    (void)arg;
    for (;;) proc_sleep(1000);
}

/* Producer / consumer pair talking through IPC */
static void pp_consumer(void* arg) {
    (void)arg;
    uint32_t sum = 0;
    for (;;) {
        int32_t from;
        uint32_t v = ipc_receive(&from);
        if (v == 0) break;
        sum += v;
        kprintf("  [consumer %d] got %u from %d (sum=%u)\n", getpid(), v, from, sum);
    }
    kprintf("  [consumer %d] done, total=%u\n", getpid(), sum);
}

static void prog_pingpong(void* arg) {
    (void)arg;
    int32_t c = proc_create(pp_consumer, NULL, 0, proc_get_prio(getpid()), "consumer");
    for (uint32_t i = 1; i <= 5; i++) {
        kprintf("  [producer %d] send %u\n", getpid(), i * 10);
        ipc_send(c, i * 10);
        proc_sleep(10);
    }
    ipc_send(c, 0);
    proc_join(c);
}

const program_t programs[] = {
    { "counter",  prog_counter,  "prints 5 times, sleeping 0.5 s between" },
    { "hog",      prog_hog,      "CPU-bound for ~1 s of CPU time" },
    { "leaker",   prog_leaker,   "allocates 6 KB and exits without freeing" },
    { "echo",     prog_echo,     "blocks on IPC and prints messages" },
    { "sleeper",  prog_sleeper,  "sleeps forever (for kill/suspend demos)" },
    { "pingpong", prog_pingpong, "producer/consumer over IPC" },
    { NULL, NULL, NULL }
};

const program_t* program_find(const char* name) {
    for (int i = 0; programs[i].name; i++)
        if (strcmp(programs[i].name, name) == 0) return &programs[i];
    return NULL;
}

/* ================================================================== */
/* Self-test suite                                                    */
/* ================================================================== */

static int passed, failed;

#define CHECK(cond, ...) do {                         \
        if (cond) { passed++; kprintf("  [PASS] "); } \
        else      { failed++; kprintf("  [FAIL] "); } \
        kprintf(__VA_ARGS__); kprintf("\n");          \
    } while (0)

static volatile int stop_flag;
static volatile int ran_flag;

static void t_spin(void* arg) {            /* CPU-bound until told to stop */
    volatile uint32_t* counter = (volatile uint32_t*)arg;
    while (!stop_flag) if (counter) (*counter)++;
}

static void t_set_flag(void* arg) {
    ran_flag = (int)(uint32_t)arg;
    proc_exit(7);
}

static void t_leak(void* arg) {
    (void)arg;
    kmalloc(4000); kmalloc(500); kmalloc(64);
}

static void t_ipc_reply(void* arg) {
    (void)arg;
    int32_t from;
    uint32_t v = ipc_receive(&from);
    ipc_send(from, v + 1);
}

static void kill_and_reap(int32_t pid) {
    proc_kill(pid);
    proc_reap(pid);
}

/* ---------------- Memory manager ---------------- */
static void test_memory(void) {
    mem_stats_t before, after, s;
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
}

/* ---------------- Process manager ---------------- */
static void test_process(void) {
    kprintf("\n== Process manager ==\n");
    int32_t me = getpid();
    int before = proc_count();

    /* Creation + process table */
    stop_flag = 0;
    int32_t p = proc_create(t_spin, NULL, 0, MIN_PRIO, "worker");
    CHECK(p > 0 && p < NPROC, "proc_create returns pid %d", p);
    CHECK(proc_get_state(p) == PR_READY, "new process is READY (lower prio, not yet running)");
    CHECK(proc_count() == before + 1, "process table holds %d live processes", proc_count());
    CHECK(proc_get(p)->parent == me, "parent pid recorded (%d)", me);
    CHECK(proc_get_state(me) == PR_CURRENT, "caller is CURRENT");

    /* Utility functions */
    CHECK(getpid() == me && getppid() == proc_get(me)->parent, "getpid()/getppid()");
    CHECK(strcmp(proc_get_name(p), "worker") == 0 && proc_find("worker") == p,
          "proc_get_name()/proc_find()");
    CHECK(proc_get_prio(p) == MIN_PRIO, "proc_get_prio() = %d", proc_get_prio(p));
    CHECK(proc_exists(p) && !proc_exists(NPROC + 3), "proc_exists()");

    /* State transitions */
    CHECK(proc_suspend(p) == 0 && proc_get_state(p) == PR_SUSPENDED, "READY -> SUSPENDED");
    CHECK(proc_resume(p) == 0 && proc_get_state(p) == PR_READY, "SUSPENDED -> READY");
    kprintf("  (expected error message for the next check)\n");
    uint32_t f = irq_save();
    int r = proc_set_state(p, PR_WAITING);
    irq_restore(f);
    CHECK(r == -1 && proc_get_state(p) == PR_READY, "illegal READY -> WAITING is rejected");

    int32_t s = proc_create(prog_sleeper, NULL, 0, proc_get_prio(me) + 1, "sleeper");
    CHECK(proc_get_state(s) == PR_SLEEPING, "higher-prio process ran at once, now SLEEPING");

    /* Running + normal termination */
    ran_flag = 0;
    int32_t h = proc_create(t_set_flag, (void*)123, 0, proc_get_prio(me) + 2, "runner");
    CHECK(ran_flag == 123, "process ran with its argument (123)");
    CHECK(proc_get_state(h) == PR_TERMINATED && proc_join(h) == 7,
          "proc_exit(7): TERMINATED with exit code 7");

    /* Termination by kill */
    CHECK(proc_kill(s) == 0 && proc_get_state(s) == PR_TERMINATED, "kill a SLEEPING process");
    CHECK(proc_kill(p) == 0 && proc_get_state(p) == PR_TERMINATED, "kill a READY process");
    CHECK(proc_kill(p) == -1, "killing it again fails");
    CHECK(proc_kill(NULL_PID) == -1, "the null process cannot be killed");
    CHECK(proc_reap(p) == 0 && proc_get_state(p) == PR_FREE, "reap: TERMINATED -> FREE (slot reusable)");
    proc_reap(s); proc_reap(h);
    CHECK(proc_count() == before, "process count back to %d", before);

    /* Table full */
    int32_t pids[NPROC];
    int n = 0;
    kprintf("  (expected 'table full' message for the next check)\n");
    for (;;) {
        int32_t q = proc_create(prog_sleeper, NULL, 2048, MIN_PRIO, "filler");
        if (q < 0) break;
        pids[n++] = q;
    }
    CHECK(n > 0 && proc_count() == NPROC, "table full after %d more processes (%d/%d), create returns -1", n, proc_count(), NPROC);
    for (int i = 0; i < n; i++) kill_and_reap(pids[i]);
    stop_flag = 1;
}

/* ---------------- Scheduler ---------------- */
static void test_scheduler(void) {
    kprintf("\n== Scheduler ==\n");
    int32_t me = getpid();
    sched_stats_t s0, s1;
    uint32_t old_q = sched_get_quantum();
    int old_aging = sched_aging_enabled();

    /* Priority preemption */
    ran_flag = 0;
    int32_t h = proc_create(t_set_flag, (void*)1, 0, proc_get_prio(me) + 1, "hi-prio");
    CHECK(ran_flag == 1, "higher-priority process preempts its creator immediately");
    proc_reap(h);

    /* Round-robin among equal priorities + context switching */
    static volatile uint32_t cnt[3];
    int32_t w[3];
    cnt[0] = cnt[1] = cnt[2] = 0;
    stop_flag = 0;
    sched_set_aging(0, 0);
    sched_set_quantum(5);
    sched_get_stats(&s0);
    for (int i = 0; i < 3; i++)
        w[i] = proc_create(t_spin, (void*)(uint32_t)&cnt[i], 0, 5, "rr");
    proc_sleep(90);                            /* let them share the CPU */
    uint32_t c0 = proc_get_cputime(w[0]), c1 = proc_get_cputime(w[1]), c2 = proc_get_cputime(w[2]);
    sched_get_stats(&s1);
    stop_flag = 1;
    for (int i = 0; i < 3; i++) { proc_join(w[i]); proc_reap(w[i]); }
    kprintf("  cpu ticks: %u / %u / %u   counters: %u / %u / %u\n", c0, c1, c2, cnt[0], cnt[1], cnt[2]);
    CHECK(c0 > 0 && c1 > 0 && c2 > 0, "all three equal-priority processes got CPU time");
    uint32_t mx = c0 > c1 ? (c0 > c2 ? c0 : c2) : (c1 > c2 ? c1 : c2);
    uint32_t mn = c0 < c1 ? (c0 < c2 ? c0 : c2) : (c1 < c2 ? c1 : c2);
    CHECK(mx - mn <= 2 * sched_get_quantum(), "CPU shared fairly (max-min = %u ticks)", mx - mn);
    CHECK(s1.context_switches > s0.context_switches + 10,
          "context switches performed: %u", s1.context_switches - s0.context_switches);

    /* Configurable time quantum: smaller quantum -> more dispatches */
    uint32_t disp[2];
    uint32_t qs[2] = { 2, 15 };
    for (int k = 0; k < 2; k++) {
        sched_set_quantum(qs[k]);
        stop_flag = 0;
        int32_t a = proc_create(t_spin, NULL, 0, 5, "qa");
        int32_t b = proc_create(t_spin, NULL, 0, 5, "qb");
        proc_sleep(60);
        disp[k] = proctab[a].quanta + proctab[b].quanta;
        stop_flag = 1;
        proc_join(a); proc_join(b); proc_reap(a); proc_reap(b);
    }
    kprintf("  quantum 2 -> %u time slices, quantum 15 -> %u time slices (in 60 ticks)\n", disp[0], disp[1]);
    CHECK(disp[0] > disp[1] * 2, "time quantum is configurable and takes effect");
    sched_set_quantum(old_q);

    /* Aging: low-priority process starves without it, runs with it */
    uint32_t low_cpu[2];
    for (int k = 0; k < 2; k++) {
        sched_set_aging(k, 10);
        stop_flag = 0;
        int32_t hi = proc_create(t_spin, NULL, 0, 8, "busy-hi");
        int32_t lo = proc_create(t_spin, NULL, 0, 3, "starving-lo");
        proc_sleep(150);
        low_cpu[k] = proc_get_cputime(lo);
        stop_flag = 1;
        proc_join(hi); proc_join(lo); proc_reap(hi); proc_reap(lo);
    }
    CHECK(low_cpu[0] == 0, "aging OFF: prio-3 process starves behind a prio-8 hog (cpu=%u)", low_cpu[0]);
    CHECK(low_cpu[1] > 0, "aging ON: prio-3 process gets CPU time (cpu=%u ticks)", low_cpu[1]);
    sched_set_aging(old_aging, DEFAULT_AGING_INTERVAL);
}

/* ---------------- IPC ---------------- */
static void test_ipc(void) {
    kprintf("\n== Inter-process communication ==\n");
    int32_t me = getpid();

    int32_t r = proc_create(t_ipc_reply, NULL, 0, proc_get_prio(me) - 1, "replier");
    proc_sleep(3);                         /* let it run and block */
    CHECK(proc_get_state(r) == PR_WAITING, "receiver blocks in WAITING state");
    CHECK(ipc_send(r, 41) == 0, "send 41 to pid %d", r);
    int32_t from = -1;
    uint32_t v = ipc_receive(&from);
    CHECK(v == 42 && from == r, "reply received: %u from pid %d", v, from);
    proc_join(r); proc_reap(r);

    int32_t s = proc_create(prog_sleeper, NULL, 0, MIN_PRIO, "mailbox");
    int ok = 0;
    for (int i = 0; i < MSGQ_SIZE; i++) ok += ipc_send(s, i + 1) == 0;
    CHECK(ok == MSGQ_SIZE && ipc_pending(s) == MSGQ_SIZE, "%d messages queued in mailbox", MSGQ_SIZE);
    CHECK(ipc_send(s, 99) == -1, "send to a full mailbox fails");
    kill_and_reap(s);
    CHECK(ipc_send(s, 1) == -1, "send to a terminated process fails");

    uint32_t d;
    CHECK(ipc_try_receive(&d, &from) == 0, "non-blocking receive on empty mailbox returns 0");
}

void selftest_main(void* arg) {
    const char* which = arg ? (const char*)arg : "all";
    int all = strcmp(which, "all") == 0;
    passed = failed = 0;

    kprintf("Running self-tests (%s) as pid %d...\n", which, getpid());
    if (all || strcmp(which, "mem") == 0)   test_memory();
    if (all || strcmp(which, "proc") == 0)  test_process();
    if (all || strcmp(which, "sched") == 0) test_scheduler();
    if (all || strcmp(which, "ipc") == 0)   test_ipc();

    kprintf("\n== Result: %d passed, %d failed ==\n", passed, failed);
    proc_exit(failed);
}
