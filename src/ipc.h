#ifndef IPC_H
#define IPC_H

#include "types.h"

#define MSG_LEN 32
#define MAILBOX_SIZE 4

typedef struct {
    int32_t sender;
    char text[MSG_LEN];
} Message;

typedef struct {
    Message msgs[MAILBOX_SIZE];
    int head;
    int tail;
    int count;
} Mailbox;

void mailbox_init(Mailbox* m);

/* Send a message to a process. Returns 1 ok, 0 if no such process or mailbox full */
int ipc_send(int32_t to_pid, const char* text);

/* Wait for a message (process becomes BLOCKED if the mailbox is empty). Returns 1 ok */
int ipc_receive(Message* out);

#endif