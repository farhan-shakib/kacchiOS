/* process.c - Process manager */
#include "process.h"
#include "scheduler.h"
#include "memory.h"
#include "arch.h"
#include "kprintf.h"
#include "string.h"

pcb_t proctab[NPROC];

static const char* state_names[] = {
    "FREE", "CURRENT", "READY", "WAITING", "SLEEPING", "SUSPENDED", "TERMINATED"
};

const char* proc_state_name(pstate_t s) {
    return (s <= PR_TERMINATED) ? state_names[s] : "?";
}

static inline int valid_pid(int32_t pid) {
    return pid >= 0 && pid < NPROC;
}

/* ------------------------------------------------------------------ */
/* State transition table: allowed[from][to]                          */
/* ------------------------------------------------------------------ */
static const uint8_t allowed[7][7] = {
    /* to:        FREE CUR READY WAIT SLEEP SUSP TERM */
    /* FREE   */ { 0,   0,   1,    0,   0,    1,   0 },
    /* CURRENT*/ { 0,   0,   1,    1,   1,    1,   1 },
    /* READY  */ { 0,   1,   0,    0,   0,    1,   1 },
    /* WAITING*/ { 0,   0,   1,    0,   0,    0,   1 },
    /* SLEEP  */ { 0,   0,   1,    0,   0,    0,   1 },
    /* SUSP   */ { 0,   0,   1,    0,   0,    0,   1 },
    /* TERM   */ { 1,   0,   0,    0,   0,    0,   0 },
};

/*
 * Change a process's state after checking the move is legal.
 * Only bookkeeping here; queue manipulation is done by the callers.
 * Must be called with interrupts disabled.
 */
int proc_set_state(int32_t pid, pstate_t to) {
    if (!valid_pid(pid)) return -1;
    pstate_t from = proctab[pid].state;
    if (!allowed[from][to]) {
        kprintf("[proc] illegal transition pid %d: %s -> %s\n",
                pid, proc_state_name(from), proc_state_name(to));
        return -1;
    }
    proctab[pid].state = to;
    if (to == PR_READY) proctab[pid].ready_since = timer_ticks();
    return 0;
}

/* ------------------------------------------------------------------ */
/* Initialisation                                                     */
/* ------------------------------------------------------------------ */
void proc_init(void) {
    memset(proctab, 0, sizeof(proctab));
    for (int i = 0; i < NPROC; i++) {
        proctab[i].pid = i;
        proctab[i].state = PR_FREE;
        proctab[i].qnext = -1;
    }

    /* The code that is running right now (kmain on the boot stack)
     * becomes the null process. It never terminates and has the
     * lowest possible priority, so it only runs when nothing else can. */
    pcb_t* n = &proctab[NULL_PID];
    n->state = PR_CURRENT;
    n->parent = NULL_PID;
    strncpy(n->name, "null", PNAME_LEN - 1);
    n->prio = n->eff_prio = 0;
    n->stack_base = NULL;          /* boot stack from boot.S, not ours to free */
    n->stack_size = 16384;
    n->dispatches = 1;
}

/* ------------------------------------------------------------------ */
/* Creation                                                           */
/* ------------------------------------------------------------------ */

/* A process whose entry function returns ends up here. */
static void proc_return_trampoline(void) {
    proc_exit(0);
}

static int32_t alloc_slot(void) {
    for (int i = 1; i < NPROC; i++)           /* prefer never-used/free slots */
        if (proctab[i].state == PR_FREE) return i;
    for (int i = 1; i < NPROC; i++)           /* then recycle terminated ones */
        if (proctab[i].state == PR_TERMINATED) {
            proctab[i].state = PR_FREE;
            return i;
        }
    return -1;
}

int32_t proc_create(proc_entry_t entry, void* arg, uint32_t stack_size,
                    uint32_t prio, const char* name) {
    if (!entry) return -1;
    if (stack_size == 0) stack_size = DEFAULT_STACK_SIZE;
    if (prio < MIN_PRIO) prio = MIN_PRIO;
    if (prio > MAX_PRIO) prio = MAX_PRIO;

    uint32_t flags = irq_save();

    int32_t pid = alloc_slot();
    if (pid < 0) {
        irq_restore(flags);
        kprintf("[proc] create '%s' failed: process table full\n", name);
        return -1;
    }

    void* stack = stack_alloc(stack_size, pid);
    if (!stack) {
        irq_restore(flags);
        kprintf("[proc] create '%s' failed: out of stack memory\n", name);
        return -1;
    }

    pcb_t* p = &proctab[pid];
    memset(p, 0, sizeof(*p));
    p->pid = pid;
    p->state = PR_FREE;
    p->parent = sched_current_pid();
    strncpy(p->name, name ? name : "proc", PNAME_LEN - 1);
    p->prio = p->eff_prio = prio;
    p->stack_base = stack;
    p->stack_size = stack_size;
    p->entry = entry;
    p->arg = arg;
    p->create_tick = timer_ticks();
    p->qnext = -1;

    /*
     * Build an initial stack that looks exactly like one ctxsw() saved,
     * so the first switch to this process "returns" into entry(arg):
     *
     *   [ arg ]                      <- entry's first argument
     *   [ proc_return_trampoline ]   <- entry's return address
     *   [ entry ]                    <- ctxsw's ret goes here
     *   [ ebp = 0 ]
     *   [ eflags = 0x202 ]           <- IF set: interrupts on when it starts
     *   [ 8 x 0 for popal ]
     */
    uint32_t* sp = (uint32_t*)(((uint32_t)stack + stack_size) & ~0xFu);
    *--sp = (uint32_t)arg;
    *--sp = (uint32_t)proc_return_trampoline;
    *--sp = (uint32_t)entry;
    *--sp = 0;
    *--sp = 0x00000202;
    for (int i = 0; i < 8; i++) *--sp = 0;
    p->saved_sp = sp;

    proc_set_state(pid, PR_READY);
    sched_enqueue(pid);
    sched_preempt_check();          /* run it now if it outranks the caller */

    irq_restore(flags);
    return pid;
}

/* ------------------------------------------------------------------ */
/* Termination                                                        */
/* ------------------------------------------------------------------ */
int proc_kill(int32_t pid) {
    if (!valid_pid(pid) || pid == NULL_PID) return -1;

    uint32_t flags = irq_save();
    pcb_t* p = &proctab[pid];

    if (p->state == PR_FREE || p->state == PR_TERMINATED) {
        irq_restore(flags);
        return -1;
    }

    if (p->state == PR_READY) sched_dequeue(pid);

    if (p->stack_base && !stack_check(p->stack_base))
        kprintf("[proc] warning: stack overflow detected in pid %d (%s)\n", pid, p->name);

    /* Release every resource the process holds. */
    uint32_t reclaimed = mem_free_owner(pid);   /* all heap blocks it allocated */
    if (reclaimed)
        kprintf("[mem] reclaimed %u heap bytes left allocated by pid %d (%s)\n",
                reclaimed, pid, p->name);
    stack_free(p->stack_base);          /* its stack (safe even if it is  */
    p->stack_base = NULL;               /* our own: nothing allocates     */
                                        /* before we switch away below)   */
    p->msg_count = 0;
    p->msg_head = 0;

    if (pid != sched_current_pid()) p->exit_code = -1;   /* killed by someone else */
    proc_set_state(pid, PR_TERMINATED);

    if (pid == sched_current_pid())
        resched();                      /* never returns */

    irq_restore(flags);
    return 0;
}

void proc_exit(int32_t code) {
    irq_disable();
    proctab[sched_current_pid()].exit_code = code;
    proc_kill(sched_current_pid());
    for (;;) cpu_halt();                /* not reached */
}

int proc_reap(int32_t pid) {
    if (!valid_pid(pid) || pid == NULL_PID) return -1;
    uint32_t flags = irq_save();
    int r = -1;
    if (proctab[pid].state == PR_TERMINATED) r = proc_set_state(pid, PR_FREE);
    irq_restore(flags);
    return r;
}

int proc_reap_all(void) {
    int n = 0;
    for (int i = 1; i < NPROC; i++)
        if (proc_reap(i) == 0) n++;
    return n;
}

/* ------------------------------------------------------------------ */
/* State transitions                                                  */
/* ------------------------------------------------------------------ */
int proc_ready(int32_t pid) {
    uint32_t flags = irq_save();
    int r = proc_set_state(pid, PR_READY);
    if (r == 0) {
        sched_enqueue(pid);
        sched_preempt_check();
    }
    irq_restore(flags);
    return r;
}

int proc_suspend(int32_t pid) {
    if (!valid_pid(pid) || pid == NULL_PID) return -1;
    uint32_t flags = irq_save();
    pstate_t s = proctab[pid].state;
    int r = -1;
    if (s == PR_READY || s == PR_CURRENT) {
        if (s == PR_READY) sched_dequeue(pid);
        r = proc_set_state(pid, PR_SUSPENDED);
        if (r == 0 && pid == sched_current_pid()) resched();
    }
    irq_restore(flags);
    return r;
}

int proc_resume(int32_t pid) {
    if (!valid_pid(pid)) return -1;
    if (proctab[pid].state != PR_SUSPENDED) return -1;
    return proc_ready(pid);
}

void proc_sleep(uint32_t ticks) {
    uint32_t flags = irq_save();
    int32_t pid = sched_current_pid();
    if (ticks == 0 || pid == NULL_PID) {
        resched_yield();
    } else {
        proctab[pid].wake_tick = timer_ticks() + ticks;
        proc_set_state(pid, PR_SLEEPING);
        resched();
    }
    irq_restore(flags);
}

void proc_yield(void) {
    uint32_t flags = irq_save();
    resched_yield();
    irq_restore(flags);
}

int proc_join(int32_t pid) {
    if (!valid_pid(pid) || pid == sched_current_pid()) return -1;
    while (proctab[pid].state != PR_TERMINATED && proctab[pid].state != PR_FREE)
        proc_sleep(1);
    return proctab[pid].exit_code;
}

/* ------------------------------------------------------------------ */
/* Utility functions                                                  */
/* ------------------------------------------------------------------ */
int32_t getpid(void)  { return sched_current_pid(); }
int32_t getppid(void) { return proctab[sched_current_pid()].parent; }

int proc_exists(int32_t pid) {
    return valid_pid(pid) && proctab[pid].state != PR_FREE &&
           proctab[pid].state != PR_TERMINATED;
}

pcb_t* proc_get(int32_t pid) {
    if (!valid_pid(pid) || proctab[pid].state == PR_FREE) return NULL;
    return &proctab[pid];
}

pstate_t proc_get_state(int32_t pid) {
    return valid_pid(pid) ? proctab[pid].state : PR_FREE;
}

const char* proc_get_name(int32_t pid) {
    return proc_get(pid) ? proctab[pid].name : "?";
}

int32_t proc_get_prio(int32_t pid) {
    return proc_get(pid) ? (int32_t)proctab[pid].prio : -1;
}

int proc_set_prio(int32_t pid, uint32_t prio) {
    if (!proc_exists(pid) || pid == NULL_PID) return -1;
    if (prio < MIN_PRIO) prio = MIN_PRIO;
    if (prio > MAX_PRIO) prio = MAX_PRIO;
    uint32_t flags = irq_save();
    proctab[pid].prio = prio;
    proctab[pid].eff_prio = prio;
    sched_preempt_check();
    irq_restore(flags);
    return 0;
}

uint32_t proc_get_cputime(int32_t pid) {
    return proc_get(pid) ? proctab[pid].cpu_ticks : 0;
}

int32_t proc_find(const char* name) {
    for (int i = 0; i < NPROC; i++)
        if (proc_exists(i) && strcmp(proctab[i].name, name) == 0) return i;
    return -1;
}

int proc_count(void) {
    int n = 0;
    for (int i = 0; i < NPROC; i++) if (proc_exists(i)) n++;
    return n;
}

void proc_print_table(void) {
    kprintf("PID PPID NAME            STATE       PRIO EFF  CPU(t)  STACK   HEAP(B) MSGS\n");
    kprintf("--- ---- --------------- ----------- ---- ---- ------- ------- ------- ----\n");
    for (int i = 0; i < NPROC; i++) {
        pcb_t* p = &proctab[i];
        if (p->state == PR_FREE) continue;
        kprintf("%-3d %-4d %-15s %-11s %-4u %-4u %-7u %-7u %-7u %u\n",
                p->pid, p->parent, p->name, proc_state_name(p->state),
                p->prio, p->eff_prio, p->cpu_ticks,
                p->state == PR_TERMINATED ? 0 : p->stack_size,
                mem_owned_by(i), p->msg_count);
    }
}
