/* kernel.c - kacchiOS: VGA console, shell, null process */
#include "types.h"
#include "serial.h"
#include "vga.h"
#include "keyboard.h"
#include "memory.h"
#include "process.h"
#include "scheduler.h"
#include "timer.h"
#include "ipc.h"
#include "tests.h"

#define MAX_INPUT 128
#define MAX_BLOCKS 16

/* null process (idle) */
static PCB null_pcb = { 0, CURRENT, 0, NULL, NULL,
                        DEFAULT_PRIORITY, DEFAULT_PRIORITY, 0, "null" };

/* heap blocks the user allocated with malloc */
static void* blocks[MAX_BLOCKS];
static unsigned int block_size[MAX_BLOCKS];

/* ---------- tiny string helpers ---------- */
static int same(const char* a, const char* b)
{
    while (*a != '\0' && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

static int starts_with(const char* s, const char* prefix)
{
    while (*prefix != '\0') {
        if (*s != *prefix) {
            return 0;
        }
        s++;
        prefix++;
    }
    return 1;
}

static int is_digit(char c)
{
    return c >= '0' && c <= '9';
}

static int to_number(const char* s)
{
    int n = 0;
    while (is_digit(*s)) {
        n = n * 10 + (*s - '0');
        s++;
    }
    return n;
}

static const char* skip_spaces(const char* s)
{
    while (*s == ' ') {
        s++;
    }
    return s;
}

/* ---------- boot log ---------- */
static void boot_ok(const char* msg)
{
    serial_puts("[");
    vga_set_color(VGA_GREEN);
    serial_puts("  OK  ");
    vga_set_color(VGA_WHITE);
    serial_puts("] ");
    serial_puts(msg);
    serial_puts("\n");
}

/* ---------- help ---------- */
static void heading(const char* h)
{
    vga_set_color(VGA_CYAN);
    serial_puts(h);
    vga_set_color(VGA_WHITE);
}

static void print_help(void)
{
    serial_puts("\n");
    heading("MEMORY\n");
    serial_puts("  mem             stack + heap usage, who owns which stack\n");
    serial_puts("  malloc N        allocate N bytes on the heap\n");
    serial_puts("  free ID         free a block you allocated\n");
    serial_puts("  memtest         automatic alloc/free/reuse/coalesce check\n");
    heading("PROCESS\n");
    serial_puts("  programs        list programs you can spawn\n");
    serial_puts("  spawn P [PRIO]  create a process (priority 1-9)\n");
    serial_puts("  ps              process table (READY/CURRENT/BLOCKED/TERMINATED)\n");
    serial_puts("  kill PID        terminate a process\n");
    serial_puts("  reap            free stacks of terminated processes\n");
    serial_puts("  send PID TEXT   IPC: message a process (wakes it if BLOCKED)\n");
    heading("SCHEDULER\n");
    serial_puts("  run             schedule READY processes until they finish\n");
    serial_puts("  q1..q9          set the time quantum (ticks)\n");
    serial_puts("  aging on|off    turn aging on or off\n");
    serial_puts("  trace on|off    print every state transition live\n");
    heading("SHORTCUTS\n");
    serial_puts("  demo aging      automatic aging OFF vs ON comparison\n");
    serial_puts("  demo ipc        automatic BLOCKED + IPC check\n");
    serial_puts("  test            run everything in order\n");
    serial_puts("  clear           clear the screen\n\n");
}

/* ---------- memory view ---------- */
static void bar(unsigned int used, unsigned int total)
{
    int width = 32;
    int filled = 0;

    if (total > 0) {
        filled = (int)((used * 32) / total);
    }
    if (used > 0 && filled == 0) {
        filled = 1;
    }

    serial_puts("[");
    for (int i = 0; i < width; i++) {
        serial_putc(i < filled ? '#' : '.');
    }
    serial_puts("] ");
}

static void show_memory(void)
{
    unsigned int free_stacks = (unsigned int)memory_get_free_stacks();
    unsigned int used_stacks = MAX_STACKS - free_stacks;
    unsigned int heap_used = (unsigned int)memory_get_allocated_bytes();

    caption("MEMORY MAP");

    serial_puts("stacks  ");
    bar(used_stacks, MAX_STACKS);
    print_dec(used_stacks);
    serial_puts(" / ");
    print_dec(MAX_STACKS);
    serial_puts(" slots used (4 KB each)\n");

    serial_puts("heap    ");
    bar(heap_used, HEAP_SIZE);
    print_dec(heap_used);
    serial_puts(" B used of ");
    print_dec(HEAP_SIZE / 1024);
    serial_puts(" KB, ");
    print_dec((unsigned int)memory_get_allocated_blocks());
    serial_puts(" allocated block(s), ");
    print_dec((unsigned int)memory_get_free_blocks());
    serial_puts(" free block(s)\n");

    serial_puts("\nstack owners:\n");
    print_process_memory();

    serial_puts("\nyour heap blocks:\n");
    int any = 0;
    for (int i = 0; i < MAX_BLOCKS; i++) {
        if (blocks[i] != NULL) {
            serial_puts("  #");
            print_dec(i);
            serial_puts("  ");
            print_dec(block_size[i]);
            serial_puts(" B at ");
            print_hex((unsigned int)blocks[i]);
            serial_puts("\n");
            any = 1;
        }
    }
    if (!any) {
        serial_puts("  (none)\n");
    }
}

/* ---------- commands with arguments ---------- */
static void cmd_malloc(const char* args)
{
    unsigned int size = (unsigned int)to_number(skip_spaces(args));

    if (size == 0) {
        serial_puts("usage: malloc BYTES\n");
        return;
    }

    for (int i = 0; i < MAX_BLOCKS; i++) {
        if (blocks[i] == NULL) {
            void* p = kmalloc(size);
            if (p == NULL) {
                vga_set_color(VGA_RED);
                serial_puts("out of heap memory\n");
                vga_set_color(VGA_WHITE);
                return;
            }
            blocks[i] = p;
            block_size[i] = size;
            serial_puts("block #");
            print_dec(i);
            serial_puts(": ");
            print_dec(size);
            serial_puts(" bytes at ");
            print_hex((unsigned int)p);
            serial_puts("\n");
            return;
        }
    }
    vga_set_color(VGA_RED);
    serial_puts("all 16 block handles are in use (free one first)\n");
    vga_set_color(VGA_WHITE);
}

static void cmd_free(const char* args)
{
    const char* p = skip_spaces(args);
    int id = to_number(p);

    if (!is_digit(*p) || id >= MAX_BLOCKS || blocks[id] == NULL) {
        serial_puts("usage: free ID (see mem for your block ids)\n");
        return;
    }
    kfree(blocks[id]);
    blocks[id] = NULL;
    block_size[id] = 0;
}

static void cmd_spawn(const char* args)
{
    char name[16];
    int i = 0;
    const char* p = skip_spaces(args);

    while (*p != '\0' && *p != ' ' && i < 15) {
        name[i++] = *p++;
    }
    name[i] = '\0';

    if (i == 0) {
        print_programs();
        return;
    }

    p = skip_spaces(p);
    int prio = is_digit(*p) ? to_number(p) : DEFAULT_PRIORITY;
    spawn_program(name, prio);
}

static void cmd_send(const char* args)
{
    const char* p = skip_spaces(args);
    int pid = to_number(p);

    while (is_digit(*p)) {
        p++;
    }
    p = skip_spaces(p);

    if (*p == '\0') {
        serial_puts("usage: send PID TEXT\n");
        return;
    }

    if (ipc_send(pid, p)) {
        serial_puts("sent to pid ");
        print_dec(pid);
        serial_puts(" (if it was BLOCKED it is READY now, type run)\n");
    } else {
        vga_set_color(VGA_RED);
        serial_puts("send failed: no such pid, or its mailbox is full (4 max)\n");
        vga_set_color(VGA_WHITE);
    }
}

static void run_command(const char* cmd)
{
    if (same(cmd, "help")) {
        print_help();
    }
    else if (same(cmd, "clear")) {
        vga_clear();
    }
    else if (same(cmd, "mem")) {
        show_memory();
    }
    else if (starts_with(cmd, "malloc")) {
        cmd_malloc(cmd + 6);
    }
    else if (starts_with(cmd, "free")) {
        cmd_free(cmd + 4);
    }
    else if (same(cmd, "memtest")) {
        demo_memory();
    }
    else if (same(cmd, "programs")) {
        print_programs();
    }
    else if (starts_with(cmd, "spawn")) {
        cmd_spawn(cmd + 5);
    }
    else if (same(cmd, "ps")) {
        caption("PROCESS: table");
        print_process_table();
    }
    else if (starts_with(cmd, "kill ")) {
        int pid = to_number(cmd + 5);
        caption("PROCESS: termination, state becomes TERMINATED");
        if (process_terminate(pid)) {
            serial_puts("terminated (run ps)\n");
        } else {
            serial_puts("no such running pid\n");
        }
    }
    else if (same(cmd, "reap")) {
        caption("PROCESS: reap, stacks of terminated processes are freed");
        process_reap();
        serial_puts("done (run mem)\n");
    }
    else if (same(cmd, "run")) {
        if (scheduler_ready_count() == 0) {
            serial_puts("nothing READY to run (use spawn first)\n");
        } else {
            demo_run();
        }
    }
    else if (cmd[0] == 'q' && cmd[1] >= '1' && cmd[1] <= '9' && cmd[2] == '\0') {
        caption("SCHEDULER: time quantum changed");
        scheduler_set_quantum(cmd[1] - '0');
        serial_puts("quantum = ");
        print_dec(scheduler_get_quantum());
        serial_puts(" ticks\n");
    }
    else if (same(cmd, "aging on")) {
        scheduler_set_aging(1);
        serial_puts("aging ON: waiting processes gain priority\n");
    }
    else if (same(cmd, "aging off")) {
        scheduler_set_aging(0);
        serial_puts("aging OFF: priorities never change while waiting\n");
    }
    else if (starts_with(cmd, "send ")) {
        cmd_send(cmd + 5);
    }
    else if (same(cmd, "demo aging")) {
        demo_aging();
    }
    else if (same(cmd, "demo ipc")) {
        demo_ipc();
    }
    else if (same(cmd, "test")) {
        demo_all();
    }
        else if (same(cmd, "aging off")) {
        scheduler_set_aging(0);
        serial_puts("aging OFF: priorities never change while waiting\n");
    }
    else if (same(cmd, "trace on")) {                    
        process_set_trace(1);
        serial_puts("trace ON: every state change is printed\n");
    }
    else if (same(cmd, "trace off")) {                   
        process_set_trace(0);
        serial_puts("trace OFF\n");
    }
    else if (starts_with(cmd, "send ")) {
        cmd_send(cmd + 5);
    }
    else {
        vga_set_color(VGA_RED);
        serial_puts("unknown command, type help\n");
        vga_set_color(VGA_WHITE);
    }
}

void kmain(void) {
    char input[MAX_INPUT];
    int pos = 0;

    serial_init();
    vga_init();

    serial_puts("kacchiOS 1.0 (i686) booting...\n");
    boot_ok("serial + VGA console");

    memory_init();
    boot_ok("memory manager: 32 stacks x 4 KB, 128 KB heap");

    scheduler_init();
    set_current_process(&null_pcb);
    scheduler_set_idle(&null_pcb);
    boot_ok("process manager: 32-slot process table");
    boot_ok("scheduler: round robin, quantum 3 ticks, aging on");

    /* Timer always runs and counts ticks. Scheduling stays OFF until
     * the user types run (scheduler_set_running). */
    timer_init(100);
    scheduler_set_running(0);
    boot_ok("timer: 100 Hz");
    boot_ok("null process (pid 0) running");

    vga_set_color(VGA_CYAN);
    serial_puts("\n");
    serial_puts("  ========================================\n");
    serial_puts("       Welcome to kacchiOS\n");
    serial_puts("       A minimal bare-metal operating system\n");
    serial_puts("  ========================================\n");
    vga_set_color(VGA_WHITE);
    serial_puts("\n");
    serial_puts("  Runs directly on the hardware, no host OS underneath.\n");
    serial_puts("  Memory manager | Process manager | Scheduler\n");
    serial_puts("\n");
    vga_set_color(VGA_YELLOW);
    serial_puts("  Type 'help' to see the available commands.\n\n");
    vga_set_color(VGA_WHITE);

    /* Main loop - the "null process" */
    while (1) {
        vga_set_color(VGA_GREEN);
        serial_puts("kacchios:~$ ");
        vga_set_color(VGA_WHITE);
        pos = 0;

        while (1) {
            char c = console_getc();

            if (c == '\r' || c == '\n') {
                input[pos] = '\0';
                serial_puts("\n");
                break;
            }
            else if ((c == '\b' || c == 0x7F) && pos > 0) {
                pos--;
                serial_puts("\b \b");
            }
            else if (c >= 32 && c < 127 && pos < MAX_INPUT - 1) {
                input[pos++] = c;
                serial_putc(c);
            }
        }

        while (pos > 0 && input[pos - 1] == ' ') {   /* ignore trailing spaces */
            pos--;
        }
        input[pos] = '\0';

        if (pos > 0) {
            run_command(input);
        }
    }
}