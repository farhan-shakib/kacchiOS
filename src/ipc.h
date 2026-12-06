/* ipc.h - Messages between processes (4 per mailbox) */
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

/* Returns 1 if sent. Wakes the receiver. */
int ipc_send(int32_t to_pid, const char* text);

/* Blocks until a message arrives */
int ipc_receive(Message* out);

#endif
