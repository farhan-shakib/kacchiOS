#ifndef PROCESS_H
#define PROCESS_H

#include "types.h"
#include "ipc.h"

/* Process states */
#define CURRENT 0
#define READY 1
#define TERMINATED 2
#define UNUSED 3
#define BLOCKED 4       /* waiting for a message */

/* Process configuration */
#define MAX_PROCESSES 32
#define STACK_SIZE 4096
#define NAME_LEN 16

#define DEFAULT_PRIORITY 1
#define MAX_PRIORITY 9

/* Process Control Block (keep stack_ptr 3rd: context_switch.S uses its offset) */
typedef struct PCB {
    int32_t pid;
    int32_t state;
    uint32_t stack_ptr;
    void (*entry)(void);
    void* stack_base;
    int32_t priority;
    int32_t base_priority;
    int32_t wait_ticks;
    char name[NAME_LEN];
    Mailbox mailbox;            /* new, added at the end so offsets don't move */
} PCB;

/* Current process functions */
PCB* get_current_process(void);
void set_current_process(PCB* p);
void set_state(PCB* p, int32_t state);

/* Process management functions */
PCB* process_create(void (*entry)(void), const char* name, int32_t priority);
int  process_terminate(int32_t pid);
void process_exit(void);
void process_reap(void);

/* Utility functions */
PCB* get_process_by_pid(int32_t pid);
int32_t get_pid(PCB* p);
int32_t get_state(PCB* p);
const char* state_name(int32_t state);
void print_process_table(void);
void print_process_memory(void);
void process_set_trace(int on);

#endif