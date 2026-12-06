/* tests.c - programs you can spawn, plus the canned demos */
#include "types.h"
#include "serial.h"
#include "vga.h"
#include "memory.h"
#include "process.h"
#include "scheduler.h"
#include "timer.h"
#include "ipc.h"
#include "tests.h"

void start_ipc_test(void);   /* from ipc_test.c */

void caption(const char* text)
{
    vga_set_color(VGA_YELLOW);
    serial_puts("\n>>> ");
    serial_puts(text);
    serial_puts(" <<<\n");
    vga_set_color(VGA_WHITE);
}

void print_hex(unsigned int n)
{
    const char* h = "0123456789abcdef";
    serial_puts("0x");
    for (int i = 28; i >= 0; i -= 4) {
        char c[2];
        c[0] = h[(n >> i) & 0xf];
        c[1] = '\0';
        serial_puts(c);
    }
}

void print_dec(unsigned int n)
{
    char buf[12];
    int i = 0;
    if (n == 0) {
        serial_puts("0");
        return;
    }
    while (n > 0) {
        buf[i++] = '0' + (n % 10);
        n = n / 10;
    }
    while (i > 0) {
        char c[2];
        c[0] = buf[--i];
        c[1] = '\0';
        serial_puts(c);
    }
}

/* scheduling ON, hand the CPU over, come back when nothing is runnable */
void run_until_done(void)
{
    scheduler_set_running(1);
    scheduler_yield();
    scheduler_set_running(0);
}

/* ================= PROGRAMS (the "loader" catalog) ================= */

#define WORK_PER_LETTER 3000000   /* tune: one quantum should print ~2-3 letters */

/* every process prints its own letter: pid 1 = A, pid 2 = B, ... */
static char my_tag(void)
{
    PCB* me = get_current_process();
    return (char)('A' + ((me->pid - 1) % 26));
}

/* worker: prints its letter 15 times, then exits */
static void prog_worker(void)
{
    char tag = my_tag();
    volatile unsigned int n = 0;
    int printed = 0;

    while (printed < 15) {
        n++;
        if (n % WORK_PER_LETTER == 0) {
            serial_putc(tag);
            printed++;
        }
    }
}

/* hog: busy for 200 ticks, prints its letter every 5 ticks */
static void prog_hog(void)
{
    char tag = my_tag();
    unsigned int start = timer_ticks();
    unsigned int last = start;

    while (timer_ticks() - start < 200) {
        if (timer_ticks() - last >= 5) {
            last = timer_ticks();
            serial_putc(tag);
        }
    }
}

/* short: one line, then exits by returning */
static void prog_short(void)
{
    serial_puts("\n[pid ");
    print_dec(get_current_process()->pid);
    serial_puts("] short: hello, exiting\n");
}

static int is_quit(const char* t)
{
    return t[0] == 'q' && t[1] == 'u' && t[2] == 'i' && t[3] == 't' && t[4] == '\0';
}

/* receiver: BLOCKED until a message arrives; the message "quit" ends it */
static void prog_receiver(void)
{
    Message m;

    for (;;) {
        ipc_receive(&m);
        serial_puts("\n[pid ");
        print_dec(get_current_process()->pid);
        serial_puts("] got from pid ");
        print_dec(m.sender);
        serial_puts(": ");
        serial_puts(m.text);
        serial_puts("\n");
        if (is_quit(m.text)) {
            return;
        }
    }
}

typedef struct {
    const char* name;
    void (*entry)(void);
    const char* info;
} Program;

#define NUM_PROGRAMS 4

static const Program programs[NUM_PROGRAMS] = {
    { "worker",   prog_worker,   "prints its letter 15 times, then exits" },
    { "hog",      prog_hog,      "busy for 200 ticks (use a high priority)" },
    { "short",    prog_short,    "prints one line and exits" },
    { "receiver", prog_receiver, "BLOCKED until you send it a message; 'quit' ends it" }
};

static int same_text(const char* a, const char* b)
{
    while (*a != '\0' && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

void print_programs(void)
{
    caption("PROGRAMS available to spawn");
    for (int i = 0; i < NUM_PROGRAMS; i++) {
        serial_puts("  ");
        serial_puts(programs[i].name);
        for (int s = 0; programs[i].name[s] != '\0'; s++) { }
        serial_puts("  ");
        serial_puts(programs[i].info);
        serial_puts("\n");
    }
    serial_puts("usage: spawn PROGRAM [PRIORITY 1-9]\n");
}

int spawn_program(const char* name, int priority)
{
    for (int i = 0; i < NUM_PROGRAMS; i++) {
        if (same_text(programs[i].name, name)) {
            PCB* p = process_create(programs[i].entry, programs[i].name, priority);
            if (p == NULL) {
                vga_set_color(VGA_RED);
                serial_puts("spawn failed: no free process slot or stack (limit 32)\n");
                vga_set_color(VGA_WHITE);
                return 0;
            }
            serial_puts("spawned pid ");
            print_dec(p->pid);
            serial_puts(" (");
            serial_puts(p->name);
            serial_puts("), priority ");
            print_dec(p->priority);
            serial_puts(", stack ");
            print_hex((unsigned int)p->stack_base);
            serial_puts(", state READY\n");
            return 1;
        }
    }
    vga_set_color(VGA_RED);
    serial_puts("no such program (type programs)\n");
    vga_set_color(VGA_WHITE);
    return 0;
}

/* ================= CANNED DEMOS ================= */

void demo_memory(void)
{
    caption("MEMORY: stack allocation, free, reuse");

    void* s1 = alloc_stack();
    void* s2 = alloc_stack();
    free_stack(s1);
    void* s3 = alloc_stack();
    if (s3 == s1) serial_puts("stack slot reused: PASS\n");
    else          serial_puts("stack slot reused: CHECK\n");
    free_stack(s2);
    free_stack(s3);

    caption("MEMORY: heap allocation, free, reuse, coalescing");

    void* a = kmalloc(64);
    void* b = kmalloc(128);
    void* c = kmalloc(64);
    serial_puts("a="); print_hex((unsigned int)a);
    serial_puts(" b="); print_hex((unsigned int)b);
    serial_puts(" c="); print_hex((unsigned int)c);
    serial_puts("\n");

    kfree(b);
    void* d = kmalloc(100);              /* should fit in b's hole */
    serial_puts("d="); print_hex((unsigned int)d);
    if (d == b) serial_puts("  PASS (hole reused)\n");
    else        serial_puts("  CHECK (not reused)\n");

    kfree(a);
    kfree(c);
    kfree(d);
    void* e = kmalloc(200);              /* needs coalescing to fit at a */
    serial_puts("e="); print_hex((unsigned int)e);
    if (e == a) serial_puts("  PASS (coalesced)\n");
    else        serial_puts("  CHECK\n");
    kfree(e);

    memory_dump_stats();
}

void demo_run(void)
{
    caption("SCHEDULER: round robin, context switch every quantum");
    serial_puts("quantum = ");
    print_dec(scheduler_get_quantum());
    serial_puts(" ticks\n");

    run_until_done();

    caption("back in the shell (try ps)");
}

/* ---------- aging demo (HI vs LO, aging OFF then ON) ---------- */
static unsigned int phase_start;
static int phase_aging;

static void start_phase(int aging_on);

static void hi_proc(void)
{
    unsigned int last = timer_ticks();
    while (timer_ticks() - phase_start < 200) {
        if (timer_ticks() - last >= 5) {
            last = timer_ticks();
            serial_puts("H");
        }
    }
}

static void lo_proc(void)
{
    int first = 1;
    int printed = 0;
    unsigned int last = timer_ticks();

    while (printed < 5) {
        if (timer_ticks() != last) {
            last = timer_ticks();
            if (first) {
                serial_puts("\n[AGING] LO first ran at tick ");
                print_dec(last - phase_start);
                serial_puts("\n");
                first = 0;
            }
            serial_puts("l");
            printed++;
        }
    }

    serial_puts("\n[AGING] LO done at tick ");
    print_dec(timer_ticks() - phase_start);
    serial_puts("\n");

    if (phase_aging == 0) {
        start_phase(1);
    } else {
        serial_puts("\n[AGING] demo finished\n");
    }
}

static void start_phase(int aging_on)
{
    phase_aging = aging_on;
    scheduler_set_aging(aging_on);

    caption(aging_on ? "AGING ON: low priority gets boosted while waiting"
                     : "AGING OFF: low priority starves behind HI");

    phase_start = timer_ticks();
    process_create(hi_proc, "HI", 5);
    process_create(lo_proc, "LO", 1);
}

void demo_aging(void)
{
    start_phase(0);
    run_until_done();
    scheduler_set_aging(1);
}

void demo_ipc(void)
{
    start_ipc_test();
    run_until_done();
}

/* everything in order (the "test" command) */
static void spawn_batch(void)
{
    spawn_program("worker", DEFAULT_PRIORITY);
    spawn_program("worker", DEFAULT_PRIORITY);
    spawn_program("worker", DEFAULT_PRIORITY);
    spawn_program("short", DEFAULT_PRIORITY);
}

void demo_all(void)
{
    demo_memory();

    caption("PROCESS: creation");
    spawn_batch();
    print_process_table();
    demo_run();
    print_process_table();
    process_reap();
    memory_dump_stats();

    caption("SCHEDULER: configurable quantum 3 -> 1");
    scheduler_set_quantum(1);
    spawn_batch();
    demo_run();
    scheduler_set_quantum(3);
    process_reap();

    demo_aging();
    demo_ipc();

    process_reap();
    memory_dump_stats();
}