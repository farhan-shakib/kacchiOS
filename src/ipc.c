/* ipc.c - Message passing between processes */
#include "ipc.h"
#include "process.h"
#include "scheduler.h"
#include "arch.h"

int ipc_send(int32_t to, uint32_t data) {
    uint32_t flags = irq_save();

    if (!proc_exists(to)) { irq_restore(flags); return -1; }
    pcb_t* r = &proctab[to];
    if (r->msg_count >= MSGQ_SIZE) { irq_restore(flags); return -1; }

    uint32_t slot = (r->msg_head + r->msg_count) % MSGQ_SIZE;
    r->msgq[slot].from = sched_current_pid();
    r->msgq[slot].data = data;
    r->msg_count++;

    if (r->state == PR_WAITING) {       /* receiver was blocked: wake it */
        proc_set_state(to, PR_READY);
        sched_enqueue(to);
        sched_preempt_check();
    }

    irq_restore(flags);
    return 0;
}

static uint32_t take(pcb_t* p, int32_t* from) {
    message_t m = p->msgq[p->msg_head];
    p->msg_head = (p->msg_head + 1) % MSGQ_SIZE;
    p->msg_count--;
    if (from) *from = m.from;
    return m.data;
}

uint32_t ipc_receive(int32_t* from) {
    uint32_t flags = irq_save();
    pcb_t* me = &proctab[sched_current_pid()];

    while (me->msg_count == 0) {        /* block until a message arrives */
        proc_set_state(me->pid, PR_WAITING);
        resched();
    }
    uint32_t data = take(me, from);

    irq_restore(flags);
    return data;
}

int ipc_try_receive(uint32_t* data, int32_t* from) {
    uint32_t flags = irq_save();
    pcb_t* me = &proctab[sched_current_pid()];
    int got = 0;
    if (me->msg_count > 0) {
        uint32_t d = take(me, from);
        if (data) *data = d;
        got = 1;
    }
    irq_restore(flags);
    return got;
}

int ipc_pending(int32_t pid) {
    pcb_t* p = proc_get(pid);
    return p ? (int)p->msg_count : -1;
}
