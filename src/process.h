/* process.h - Process manager: process table, creation, states, termination */
#ifndef PROCESS_H
#define PROCESS_H

#include "types.h"

#define NPROC        16        /* size of the process table          */
#define PNAME_LEN    16
#define NULL_PID     0         /* the null (idle) process            */
#define MIN_PRIO     1         /* lowest priority a user process gets */
#define MAX_PRIO     40        /* highest priority (aging cap too)   */
#define DEFAULT_PRIO 10
#define MSGQ_SIZE    8         /* IPC mailbox slots per process      */

/*
 * Process states. The assignment requires CURRENT, READY and TERMINATED;
 * WAITING, SLEEPING and SUSPENDED are the bonus states.
 *
 *              create
 *   (FREE) ------------> READY <------------------------------+
 *                         |  ^                                |
 *               dispatch  |  | preempt / yield                | wake-up / message
 *                         v  |                                |
 *                       CURRENT ---- sleep -----> SLEEPING ---+
 *                         |  |------ receive ---> WAITING ----+
 *                         |  +------ suspend ---> SUSPENDED --(resume)--> READY
 *                         v
 *                     TERMINATED ---- reap ----> (FREE)
 *
 * READY, SLEEPING, WAITING and SUSPENDED processes can also be killed
 * directly (-> TERMINATED); a READY process can also be suspended.
 */
typedef enum {
    PR_FREE = 0,      /* table slot unused                     */
    PR_CURRENT,       /* running on the CPU (exactly one)      */
    PR_READY,         /* runnable, waiting in the ready queue  */
    PR_WAITING,       /* blocked in ipc_receive()              */
    PR_SLEEPING,      /* blocked in proc_sleep() until a tick  */
    PR_SUSPENDED,     /* stopped by proc_suspend()             */
    PR_TERMINATED     /* finished; resources already released  */
} pstate_t;

typedef void (*proc_entry_t)(void* arg);

typedef struct {
    int32_t  from;
    uint32_t data;
} message_t;

/* Process Control Block - one entry of the process table */
typedef struct {
    pstate_t  state;
    int32_t   pid;
    int32_t   parent;               /* pid of creator                         */
    char      name[PNAME_LEN];

    uint32_t  prio;                 /* base priority (set by creator/setprio) */
    uint32_t  eff_prio;             /* effective priority (raised by aging)   */

    uint32_t* saved_sp;             /* stack pointer saved by ctxsw           */
    void*     stack_base;           /* lowest address of the stack            */
    uint32_t  stack_size;

    proc_entry_t entry;
    void*     arg;

    uint32_t  create_tick;          /* when it was created                    */
    uint32_t  cpu_ticks;            /* timer ticks spent running              */
    uint32_t  wake_tick;            /* SLEEPING: tick to wake at              */
    uint32_t  ready_since;          /* tick it last entered READY (for aging) */
    uint32_t  dispatches;           /* how many times it was given the CPU    */
    uint32_t  quanta;               /* how many fresh time slices it received */
    int32_t   exit_code;

    /* IPC mailbox (circular buffer) */
    message_t msgq[MSGQ_SIZE];
    uint32_t  msg_head;
    uint32_t  msg_count;

    uint32_t  qleft;                /* unused quantum kept after preemption   */
    int32_t   qnext;                /* ready-queue link (used by scheduler)   */
} pcb_t;

extern pcb_t proctab[NPROC];

/* ---- Setup ---- */
void    proc_init(void);    /* turns the boot context into the null process */

/* ---- Creation / termination ---- */
int32_t proc_create(proc_entry_t entry, void* arg, uint32_t stack_size,
                    uint32_t prio, const char* name);
int     proc_kill(int32_t pid);             /* terminate any process   */
void    proc_exit(int32_t code);            /* terminate the caller    */
int     proc_reap(int32_t pid);             /* TERMINATED -> FREE      */
int     proc_reap_all(void);

/* ---- State transitions ---- */
int     proc_set_state(int32_t pid, pstate_t new_state);  /* validated transition */
int     proc_ready(int32_t pid);            /* make READY + queue it   */
int     proc_suspend(int32_t pid);
int     proc_resume(int32_t pid);
void    proc_sleep(uint32_t ticks);         /* caller sleeps            */
void    proc_yield(void);                   /* give up the CPU          */
int     proc_join(int32_t pid);             /* wait until pid terminates, returns exit code */

/* ---- Utility functions ---- */
int32_t     getpid(void);
int32_t     getppid(void);
int         proc_exists(int32_t pid);       /* slot in use and not TERMINATED */
pcb_t*      proc_get(int32_t pid);          /* NULL if pid invalid/free       */
pstate_t    proc_get_state(int32_t pid);
const char* proc_get_name(int32_t pid);
int32_t     proc_get_prio(int32_t pid);
int         proc_set_prio(int32_t pid, uint32_t prio);
uint32_t    proc_get_cputime(int32_t pid);
int32_t     proc_find(const char* name);    /* pid of first live process with name */
int         proc_count(void);               /* live processes                  */
const char* proc_state_name(pstate_t s);
void        proc_print_table(void);

#endif
