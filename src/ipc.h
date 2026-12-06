/* ipc.h - Inter-process communication by message passing
 *
 * Every process owns a small mailbox (MSGQ_SIZE messages, FIFO).
 *   ipc_send()        - non-blocking; fails if the mailbox is full or the
 *                       receiver does not exist. Wakes a receiver that is
 *                       WAITING and lets it preempt if it has higher priority.
 *   ipc_receive()     - blocking; the caller goes to the WAITING state until
 *                       a message arrives.
 *   ipc_try_receive() - non-blocking variant.
 */
#ifndef IPC_H
#define IPC_H

#include "types.h"

int      ipc_send(int32_t to, uint32_t data);                /* 0 ok, -1 error  */
uint32_t ipc_receive(int32_t* from);                         /* blocks          */
int      ipc_try_receive(uint32_t* data, int32_t* from);     /* 1 got, 0 empty  */
int      ipc_pending(int32_t pid);                           /* queued messages */

#endif
