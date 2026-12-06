#include "process.h"
#include "memory.h"
#include "scheduler.h"
#include "serial.h"

#define PRINT(s) serial_puts(s)
static void print_number(int32_t n);   
static int trace_on = 0;

void process_set_trace(int on)
{
    trace_on = on;
}

static PCB process_table[MAX_PROCESSES];
static PCB* current_process = NULL;
static int32_t next_pid = 1;
static int process_table_initialized = 0;

/* ---------- small helpers ---------- */
static void copy_name(char* dst, const char* src)
{
    int i = 0;
    while (src != NULL && src[i] != '\0' && i < NAME_LEN - 1) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static void clear_slot(PCB* p)
{
    p->pid = -1;
    p->state = UNUSED;
    p->stack_ptr = 0;
    p->entry = NULL;
    p->stack_base = NULL;
    p->priority = DEFAULT_PRIORITY;
    p->base_priority = DEFAULT_PRIORITY;
    p->wait_ticks = 0;
    p->name[0] = '\0';
    mailbox_init(&p->mailbox);
}

static void process_table_init(void)
{
    if (process_table_initialized) {
        return;
    }
    for (int i = 0; i < MAX_PROCESSES; i++) {
        clear_slot(&process_table[i]);
    }
    next_pid = 1;
    process_table_initialized = 1;
}

/* ---------- current process ---------- */
PCB* get_current_process(void)
{
    return current_process;
}

void set_current_process(PCB* p)
{
    current_process = p;
}

void set_state(PCB* p, int32_t state)
{
    if (p == NULL) {
        return;
    }

    if (trace_on && p->state != state) {
        PRINT("[state] pid ");
        print_number(p->pid);
        PRINT(" ");
        PRINT(state_name(p->state));
        PRINT(" -> ");
        PRINT(state_name(state));
        PRINT("\n");
    }
    p->state = state;
}

/* ---------- utility functions ---------- */
PCB* get_process_by_pid(int32_t pid)
{
    process_table_init();
    if (pid < 0) {
        return NULL;
    }

    unsigned int flags = irq_save();
    for (int i = 0; i < MAX_PROCESSES; i++) {
        if (process_table[i].state != UNUSED && process_table[i].pid == pid) {
            irq_restore(flags);
            return &process_table[i];
        }
    }
    irq_restore(flags);
    return NULL;
}

int32_t get_pid(PCB* p)
{
    return (p != NULL) ? p->pid : -1;
}

int32_t get_state(PCB* p)
{
    return (p != NULL) ? p->state : UNUSED;
}

const char* state_name(int32_t state)
{
    if (state == CURRENT)    return "CURRENT";
    if (state == READY)      return "READY";
    if (state == TERMINATED) return "TERMINATED";
    if (state == BLOCKED)    return "BLOCKED";
    return "UNUSED";
}

static void print_number(int32_t n)
{
    char buf[12];
    int i = 0;
    if (n < 0) {
        PRINT("-");
        n = -n;
    }
    if (n == 0) {
        PRINT("0");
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
        PRINT(c);
    }
}

static void pad(const char* s, int width)
{
    int len = 0;
    while (s[len] != '\0') {
        len++;
    }
    PRINT(s);
    for (int i = len; i < width; i++) {
        PRINT(" ");
    }
}

void print_process_table(void)
{
    process_table_init();
    PRINT("\n PID  NAME        STATE       PRIO\n");
    PRINT(" -----------------------------------\n");
    for (int i = 0; i < MAX_PROCESSES; i++) {
        PCB* p = &process_table[i];
        if (p->state == UNUSED) {
            continue;
        }
        PRINT(" ");
        print_number(p->pid);
        PRINT(p->pid < 10 ? "    " : "   ");
        pad(p->name, 12);
        pad(state_name(p->state), 12);
        print_number(p->priority);
        PRINT("\n");
    }
}

/* ---------- starting point of every new process ---------- */
static void process_trampoline(void)
{
    if (scheduler_preemptive()) {
        __asm__ volatile ("sti");
    }

    PCB* cur = get_current_process();

    if (cur == NULL || cur->entry == NULL) {
        process_exit();
    }

    cur->entry();
    process_exit();   /* entry returned -> process is done */
}

/* ---------- create ---------- */
PCB* process_create(void (*entry)(void), const char* name, int32_t priority)
{
    process_reap();
    process_table_init();

    if (entry == NULL) {
        return NULL;
    }
    if (priority < 1 || priority > MAX_PRIORITY) {
        priority = DEFAULT_PRIORITY;
    }

    unsigned int flags = irq_save();

    /* 1. find a free slot */
    PCB* p = NULL;
    for (int i = 0; i < MAX_PROCESSES; i++) {
        if (process_table[i].state == UNUSED) {
            p = &process_table[i];
            break;
        }
    }
    if (p == NULL) {
        irq_restore(flags);
        return NULL;
    }

    /* 2. get a stack from the memory manager */
    void* stack = alloc_stack();
    if (stack == NULL) {
        irq_restore(flags);
        return NULL;
    }

    /* 3. build the first stack frame (matches context_switch.S) */
    uint32_t* sp = (uint32_t*)((uint8_t*)stack + STACK_SIZE);
    *--sp = (uint32_t)process_exit;        /* 36(%esp): return address */
    *--sp = (uint32_t)process_trampoline;  /* 32(%esp): ret jumps here */
    for (int i = 0; i < 8; i++) {
        *--sp = 0;                         /* popal registers */
    }

    /* 4. fill the PCB */
    p->pid = next_pid++;
    p->state = READY;
    p->stack_ptr = (uint32_t)sp;
    p->entry = entry;
    p->stack_base = stack;
    p->priority = priority;
    p->base_priority = priority;
    p->wait_ticks = 0;
    copy_name(p->name, name);

    /* 5. hand it to the scheduler */
    if (!scheduler_add(p)) {
        free_stack(stack);
        clear_slot(p);
        irq_restore(flags);
        return NULL;
    }

    irq_restore(flags);
    return p;
}

/* ---------- terminate ---------- */
void process_exit(void)
{
    PCB* cur = get_current_process();

    if (cur != NULL) {
        set_state(cur, TERMINATED);
    }

    scheduler_yield();

    for (;;) {
        __asm__ volatile ("hlt");
    }
}

int process_terminate(int32_t pid)
{
    PCB* p = get_process_by_pid(pid);
    if (p == NULL || p->state == TERMINATED) {
        return 0;
    }
    if (p == get_current_process()) {
        process_exit();      /* never returns */
    }
    set_state(p, TERMINATED);  /* reaper frees it later */
    return 1;
}

/* ---------- free memory of dead processes ---------- */
void process_reap(void)
{
    process_table_init();

    PCB* cur = get_current_process();
    unsigned int flags = irq_save();

    for (int i = 0; i < MAX_PROCESSES; i++) {
        PCB* p = &process_table[i];

        if (p->state == TERMINATED && p != cur) {
            if (p->stack_base != NULL) {
                free_stack(p->stack_base);
            }
            clear_slot(p);
        }
    }

    irq_restore(flags);
}
static void print_hex_p(unsigned int n)
{
    const char* h = "0123456789abcdef";
    PRINT("0x");
    for (int i = 28; i >= 0; i -= 4) {
        char c[2];
        c[0] = h[(n >> i) & 0xf];
        c[1] = '\0';
        PRINT(c);
    }
}

/* which process owns which stack */
void print_process_memory(void)
{
    process_table_init();
    for (int i = 0; i < MAX_PROCESSES; i++) {
        PCB* p = &process_table[i];
        if (p->state == UNUSED) {
            continue;
        }
        PRINT("  pid ");
        print_number(p->pid);
        PRINT(p->pid < 10 ? "   " : "  ");
        pad(p->name, 10);
        PRINT("stack ");
        print_hex_p((unsigned int)p->stack_base);
        PRINT("  ");
        PRINT(state_name(p->state));
        PRINT("\n");
    }
}