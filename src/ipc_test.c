/* ipc_test.c - tests IPC and the BLOCKED state */
#include "types.h"
#include "serial.h"
#include "process.h"
#include "ipc.h"
#include "memory.h"
#include "timer.h"

static int receiver_pid;

static void print_dec(unsigned int n)
{
    char buf[12];
    int i = 0;
    if (n == 0) {
        serial_puts("0");
        return;
    }
    while (n > 0) {
        buf[i++] = '0' + (n % 10);
        n = n / 10;
    }
    while (i > 0) {
        char c[2];
        c[0] = buf[--i];
        c[1] = '\0';
        serial_puts(c);
    }
}

static void wait_ticks(unsigned int n)
{
    unsigned int start = timer_ticks();
    while (timer_ticks() - start < n) { }
}

static void receiver(void)
{
    Message m;

    for (int i = 0; i < 3; i++) {
        serial_puts("[IPC] receiver waiting...\n");
        ipc_receive(&m);                    /* BLOCKED until a message arrives */
        serial_puts("[IPC] receiver got from pid ");
        print_dec(m.sender);
        serial_puts(": ");
        serial_puts(m.text);
        serial_puts("\n");
    }
    serial_puts("[IPC] receiver done\n");
}

static void lazy(void)
{
    wait_ticks(200);                        /* never reads its mailbox */
}

static void sender(void)
{
    wait_ticks(50);
    serial_puts("\n[IPC] states while receiver waits:\n");
    print_process_table();                  /* receiver should show BLOCKED */

    ipc_send(receiver_pid, "hello");
    wait_ticks(20);
    ipc_send(receiver_pid, "from");
    wait_ticks(20);
    ipc_send(receiver_pid, "kacchiOS");
    wait_ticks(20);

    /* receiver has exited by now, so this must fail */
    serial_puts("\n[IPC] send to terminated pid: ");
    serial_puts(ipc_send(receiver_pid, "anyone?") ? "ok (unexpected)\n" : "FAILED (expected)\n");

    /* mailbox is bounded: 4 fit, the 5th is rejected */
    PCB* z = process_create(lazy, "lazy", DEFAULT_PRIORITY);
    if (z != NULL) {
        for (int i = 1; i <= 5; i++) {
            int ok = ipc_send(z->pid, "x");
            serial_puts("[IPC] send #");
            print_dec(i);
            serial_puts(ok ? " ok\n" : " FAILED (mailbox full)\n");
        }
    }

    wait_ticks(250);
    process_reap();
    serial_puts("\n[IPC] test finished\n");
    print_process_table();
    memory_dump_stats();
}

void start_ipc_test(void)
{
    serial_puts("\n[IPC] ===== IPC + BLOCKED state test =====\n");

    PCB* r = process_create(receiver, "receiver", DEFAULT_PRIORITY);
    if (r == NULL) {
        serial_puts("[IPC] could not create receiver\n");
        return;
    }
    receiver_pid = r->pid;
    process_create(sender, "sender", DEFAULT_PRIORITY);
}