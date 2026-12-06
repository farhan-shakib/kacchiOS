/* scheduler.c - Scheduler and context switching (policy in scheduler.h) */
#include "scheduler.h"
#include "process.h"
#include "memory.h"
#include "arch.h"
#include "kprintf.h"

extern void ctxsw(uint32_t** old_sp, uint32_t* new_sp);   /* ctxsw.S */

static int32_t  currpid = NULL_PID;
static int32_t  rq_head = -1, rq_tail = -1;   /* FIFO ready queue (linked via qnext) */
static uint32_t quantum = DEFAULT_QUANTUM;
static uint32_t remaining = DEFAULT_QUANTUM;  /* ticks left for the current process */
static int      aging_on = 1;
static uint32_t aging_interval = DEFAULT_AGING_INTERVAL;
static int      trace = 0;
static sched_stats_t stats;

void sched_init(void) {
    currpid = NULL_PID;
    rq_head = rq_tail = -1;
    remaining = quantum;
}

int32_t sched_current_pid(void) { return currpid; }

/* ---------------- Ready queue ---------------- */

void sched_enqueue(int32_t pid) {
    proctab[pid].qnext = -1;
    if (rq_tail < 0) rq_head = pid;
    else proctab[rq_tail].qnext = pid;
    rq_tail = pid;
}

/* A process preempted by a higher-priority one goes back to the FRONT,
 * so it resumes its unfinished quantum before its equal-priority peers. */
static void sched_enqueue_front(int32_t pid) {
    proctab[pid].qnext = rq_head;
    rq_head = pid;
    if (rq_tail < 0) rq_tail = pid;
}

void sched_dequeue(int32_t pid) {
    int32_t prev = -1, cur = rq_head;
    while (cur >= 0 && cur != pid) { prev = cur; cur = proctab[cur].qnext; }
    if (cur < 0) return;
    if (prev < 0) rq_head = proctab[cur].qnext;
    else proctab[prev].qnext = proctab[cur].qnext;
    if (rq_tail == pid) rq_tail = prev;
    proctab[pid].qnext = -1;
}

/* Highest effective priority wins; among equals, the one queued first
 * (strict '>' keeps FIFO order) -> round-robin for equal priorities. */
int32_t sched_peek_best(void) {
    int32_t best = -1;
    for (int32_t p = rq_head; p >= 0; p = proctab[p].qnext)
        if (best < 0 || proctab[p].eff_prio > proctab[best].eff_prio) best = p;
    return best;
}

int sched_ready_count(void) {
    int n = 0;
    for (int32_t p = rq_head; p >= 0; p = proctab[p].qnext) n++;
    return n;
}

void sched_print_queue(void) {
    uint32_t flags = irq_save();
    char line[256];
    int n = ksnprintf(line, sizeof(line), "Ready queue (head->tail):");
    for (int32_t p = rq_head; p >= 0 && n < 200; p = proctab[p].qnext)
        n += ksnprintf(line + n, sizeof(line) - n, " %d(%s,p%u)",
                       p, proctab[p].name, proctab[p].eff_prio);
    irq_restore(flags);
    kprintf("%s\n", line);
}

/* ---------------- Core: pick next and switch ---------------- */

/*
 * mode RS_PREEMPT: only switch to a strictly higher priority process;
 *                  the preempted process keeps its unused quantum and
 *                  goes to the front of the queue.
 * mode RS_EXPIRE / RS_YIELD: also switch to an equal priority process;
 *                  the old process goes to the back (round-robin).
 * If the current process is no longer CURRENT (it blocked, slept, was
 * suspended or terminated) we must switch regardless.
 */
#define RS_PREEMPT 0
#define RS_EXPIRE  1
#define RS_YIELD   2

static void do_resched(int mode) {
    int allow_equal = (mode != RS_PREEMPT);
    pcb_t* old = &proctab[currpid];
    int32_t next = sched_peek_best();

    if (old->state == PR_CURRENT) {
        uint32_t op = old->eff_prio;
        if (next < 0 || proctab[next].eff_prio < op ||
            (proctab[next].eff_prio == op && !allow_equal)) {
            if (allow_equal) {                  /* nobody to share with: new quantum */
                remaining = quantum;
                old->eff_prio = old->prio;      /* slice over: aging boost used up */
                old->quanta++;
            }
            return;
        }
        proc_set_state(currpid, PR_READY);
        if (mode == RS_PREEMPT && remaining > 0) {
            old->qleft = remaining;         /* resume the rest of it later */
            sched_enqueue_front(currpid);
        } else {
            old->qleft = 0;
            old->eff_prio = old->prio;      /* slice over: aging boost used up */
            sched_enqueue(currpid);         /* back of the line */
        }
        if (mode == RS_YIELD) stats.voluntary++; else stats.preemptions++;
    } else {
        old->qleft = 0;
        old->eff_prio = old->prio;          /* blocked/exited: boost used up */
        stats.voluntary++;
    }

    if (next < 0) {                 /* cannot happen: null process is always runnable */
        kprintf("[sched] no runnable process!\n");
        for (;;) cpu_halt();
    }

    sched_dequeue(next);
    pcb_t* new = &proctab[next];
    proc_set_state(next, PR_CURRENT);
    new->dispatches++;
    if (new->qleft == 0) new->quanta++;
    remaining = new->qleft ? new->qleft : quantum;
    new->qleft = 0;
    stats.context_switches++;

    if (old->stack_base && old->state != PR_TERMINATED && !stack_check(old->stack_base))
        kprintf("[sched] warning: stack overflow in pid %d (%s)\n", old->pid, old->name);

    if (trace)
        kprintf("[ctxsw] %d(%s,%s) -> %d(%s)\n", old->pid, old->name,
                proc_state_name(old->state), new->pid, new->name);

    int32_t oldpid = currpid;
    currpid = next;
    if (oldpid != next)
        ctxsw(&proctab[oldpid].saved_sp, new->saved_sp);
    /* Execution continues here when 'old' is scheduled again. */
}

void resched(void)             { do_resched(RS_PREEMPT); }
void resched_yield(void)       { do_resched(RS_YIELD); }
void sched_preempt_check(void) {
    if (proctab[currpid].state != PR_CURRENT) { do_resched(RS_PREEMPT); return; }
    int32_t best = sched_peek_best();
    if (best >= 0 && proctab[best].eff_prio > proctab[currpid].eff_prio)
        do_resched(RS_PREEMPT);
}

/* ---------------- Timer tick ---------------- */

void sched_tick(uint32_t now) {
    int wake = 0;

    if (currpid == NULL_PID) stats.idle_ticks++;
    proctab[currpid].cpu_ticks++;

    for (int i = 1; i < NPROC; i++) {
        pcb_t* p = &proctab[i];

        /* Wake sleepers whose time has come. */
        if (p->state == PR_SLEEPING && (int32_t)(now - p->wake_tick) >= 0) {
            proc_set_state(i, PR_READY);
            sched_enqueue(i);
            wake = 1;
        }
        /* Aging: boost processes that have waited a full interval. */
        else if (aging_on && p->state == PR_READY && p->eff_prio < MAX_PRIO &&
                 now - p->ready_since >= aging_interval) {
            p->eff_prio++;
            p->ready_since = now;   /* next boost after another interval */
            stats.aging_boosts++;
        }
    }

    if (remaining > 0) remaining--;

    if (remaining == 0)
        do_resched(RS_EXPIRE);  /* quantum expired: round-robin */
    else if (wake)
        sched_preempt_check();  /* a woken process may outrank us */
}

/* ---------------- Configuration ---------------- */

void sched_set_quantum(uint32_t ticks) {
    if (ticks < 1) ticks = 1;
    if (ticks > 1000) ticks = 1000;
    uint32_t flags = irq_save();
    quantum = ticks;
    if (remaining > quantum) remaining = quantum;
    irq_restore(flags);
}

uint32_t sched_get_quantum(void) { return quantum; }

void sched_set_aging(int enabled, uint32_t interval) {
    uint32_t flags = irq_save();
    aging_on = enabled;
    if (interval) aging_interval = interval;
    if (!enabled)                       /* drop any boosts already given */
        for (int i = 0; i < NPROC; i++) proctab[i].eff_prio = proctab[i].prio;
    irq_restore(flags);
}

int      sched_aging_enabled(void)  { return aging_on; }
uint32_t sched_aging_interval(void) { return aging_interval; }

void sched_get_stats(sched_stats_t* st) {
    uint32_t flags = irq_save();
    *st = stats;
    irq_restore(flags);
}

void sched_set_trace(int on) { trace = on; }
