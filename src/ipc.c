/* ipc.c - Messages between processes */
#include "ipc.h"
#include "process.h"
#include "scheduler.h"

static void copy_text(char* dst, const char* src)
{
    int i = 0;
    while (src != NULL && src[i] != '\0' && i < MSG_LEN - 1) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

void mailbox_init(Mailbox* m)
{
    m->head = 0;
    m->tail = 0;
    m->count = 0;
}

int ipc_send(int32_t to_pid, const char* text)
{
    PCB* me = get_current_process();
    PCB* to = get_process_by_pid(to_pid);

    if (to == NULL || to->state == TERMINATED) {
        return 0;
    }

    unsigned int flags = irq_save();

    Mailbox* m = &to->mailbox;
    if (m->count >= MAILBOX_SIZE) {
        irq_restore(flags);
        return 0;                          /* Mailbox full */
    }

    Message* slot = &m->msgs[m->tail];
    slot->sender = (me != NULL) ? me->pid : -1;
    copy_text(slot->text, text);
    m->tail = (m->tail + 1) % MAILBOX_SIZE;
    m->count++;

    /* Wake the receiver if it is waiting */
    if (to->state == BLOCKED) {
        scheduler_add(to);
    }

    irq_restore(flags);
    return 1;
}

int ipc_receive(Message* out)
{
    PCB* me = get_current_process();
    if (me == NULL || out == NULL) {
        return 0;
    }

    unsigned int flags = irq_save();

    /* Mailbox empty: sleep until a message arrives */
    while (me->mailbox.count == 0) {
        set_state(me, BLOCKED);
        scheduler_yield();
    }

    Message* slot = &me->mailbox.msgs[me->mailbox.head];
    out->sender = slot->sender;
    copy_text(out->text, slot->text);
    me->mailbox.head = (me->mailbox.head + 1) % MAILBOX_SIZE;
    me->mailbox.count--;

    irq_restore(flags);
    return 1;
}
