/* scheduler.h - Preemptive priority scheduler with round-robin and aging
 *
 * POLICY
 *   1. The READY process with the highest effective priority runs.
 *   2. Processes of equal priority share the CPU round-robin: each gets a
 *      time quantum (default 5 ticks = 50 ms, configurable at run time),
 *      then goes to the back of the ready queue.
 *   3. A process that becomes READY with a higher priority than the
 *      running one preempts it immediately.
 *   4. AGING: every aging interval, each process waiting in the ready
 *      queue has its effective priority raised by one (up to MAX_PRIO).
 *      When it finishes its time slice (or blocks) its effective
 *      priority drops back to its base priority. This guarantees low-priority processes eventually
 *      run even when higher-priority ones are always runnable.
 *   5. The null process (pid 0, priority 0) runs only when nothing else
 *      can; it halts the CPU until the next interrupt.
 */
#ifndef SCHEDULER_H
#define SCHEDULER_H

#include "types.h"

#define DEFAULT_QUANTUM        5    /* ticks */
#define DEFAULT_AGING_INTERVAL 10   /* ticks between +1 priority boosts */

typedef struct {
    uint32_t context_switches;
    uint32_t preemptions;        /* switches caused by quantum expiry / higher prio */
    uint32_t voluntary;          /* switches caused by block, sleep, yield, exit    */
    uint32_t aging_boosts;
    uint32_t idle_ticks;         /* ticks spent in the null process */
} sched_stats_t;

void     sched_init(void);
int32_t  sched_current_pid(void);

/* Ready queue */
void     sched_enqueue(int32_t pid);
void     sched_dequeue(int32_t pid);
int32_t  sched_peek_best(void);          /* highest-priority ready pid, -1 if none */
int      sched_ready_count(void);
void     sched_print_queue(void);

/* Rescheduling (all must be called with interrupts disabled) */
void     resched(void);              /* current gave up the CPU, or check preemption */
void     resched_yield(void);        /* let an equal/higher priority process run     */
void     sched_preempt_check(void);  /* switch only if someone outranks current      */

/* Timer hook (called from the timer interrupt) */
void     sched_tick(uint32_t now);

/* Configuration */
void     sched_set_quantum(uint32_t ticks);
uint32_t sched_get_quantum(void);
void     sched_set_aging(int enabled, uint32_t interval);
int      sched_aging_enabled(void);
uint32_t sched_aging_interval(void);
void     sched_get_stats(sched_stats_t* st);
void     sched_set_trace(int on);    /* print every context switch */

#endif
