/* shell.c - Interactive command shell
 *
 * Runs as an ordinary process (priority SHELL_PRIO). While waiting for
 * input it sleeps 5 ticks (50 ms) at a time instead of spinning, so other
 * processes (and the null process) get the CPU.
 */
#include "shell.h"
#include "programs.h"
#include "process.h"
#include "scheduler.h"
#include "memory.h"
#include "ipc.h"
#include "arch.h"
#include "serial.h"
#include "kprintf.h"
#include "string.h"

#define MAX_INPUT 128
#define MAX_ARGS  6

static int read_line(char* buf, int max) {
    int pos = 0;
    for (;;) {
        while (!serial_haschar()) proc_sleep(5);   /* SLEEPING 50 ms, not busy-waiting */
        char c = serial_getc();
        if (c == '\r' || c == '\n') {
            buf[pos] = '\0';
            kprintf("\n");
            return pos;
        } else if ((c == '\b' || c == 0x7F) && pos > 0) {
            pos--;
            kprintf("\b \b");
        } else if (c >= 32 && c < 127 && pos < max - 1) {
            buf[pos++] = c;
            serial_putc(c);
        }
    }
}

static int split(char* line, char* argv[]) {
    int argc = 0;
    while (*line && argc < MAX_ARGS) {
        while (*line == ' ') *line++ = '\0';
        if (!*line) break;
        argv[argc++] = line;
        while (*line && *line != ' ') line++;
    }
    return argc;
}

static uint32_t parse_hex(const char* s) {
    uint32_t v = 0;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    for (; *s; s++) {
        char c = *s;
        if (c >= '0' && c <= '9') v = v * 16 + (c - '0');
        else if (c >= 'a' && c <= 'f') v = v * 16 + (c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v = v * 16 + (c - 'A' + 10);
        else break;
    }
    return v;
}

static int need_pid(int argc, char* argv[], int32_t* pid) {
    if (argc < 2) { kprintf("usage: %s <pid>\n", argv[0]); return 0; }
    *pid = atoi(argv[1]);
    if (!proc_get(*pid)) { kprintf("no such process: %d\n", *pid); return 0; }
    return 1;
}

static void cmd_help(void) {
    kprintf(
    "Processes\n"
    "  ps                     process table\n"
    "  run <prog> [prio]      start a program in the background\n"
    "  programs               list programs\n"
    "  kill <pid>             terminate a process\n"
    "  suspend <pid>          READY -> SUSPENDED\n"
    "  resume <pid>           SUSPENDED -> READY\n"
    "  prio <pid> <n>         change priority (%d..%d)\n"
    "  info <pid>             details of one process\n"
    "  reap                   free all TERMINATED table slots\n"
    "  send <pid> <number>    send an IPC message\n", MIN_PRIO, MAX_PRIO);
    kprintf(
    "Scheduler\n"
    "  sched                  policy, settings and statistics\n"
    "  queue                  show the ready queue\n"
    "  quantum [ticks]        show/set the time quantum (1 tick = 10 ms)\n"
    "  aging on|off [ticks]   enable/disable aging, set its interval\n"
    "  trace on|off           print every context switch\n");
    kprintf(
    "Memory\n"
    "  mem                    heap and stack statistics\n"
    "  memmap                 block-by-block map\n"
    "  alloc <bytes>          allocate heap memory (owned by the shell)\n"
    "  free <hex address>     free it\n"
    "Tests\n"
    "  test [mem|proc|sched|ipc|all]   run the automated self-tests\n"
    "Other\n"
    "  uptime, help\n");
}

static void print_stats(const char* name, mem_stats_t* s) {
    kprintf("%-6s total %7u  used %7u  free %7u  largest free %7u  fragments %u  live blocks %u  allocs %u  frees %u  failed %u\n",
            name, s->total, s->used, s->free, s->largest_free, s->free_blocks,
            s->used_blocks, s->allocs, s->frees, s->failures);
}

static void cmd_info(int32_t pid) {
    pcb_t* p = proc_get(pid);
    kprintf("pid %d '%s'  state %s  parent %d\n", p->pid, p->name,
            proc_state_name(p->state), p->parent);
    kprintf("  priority base %u, effective %u\n", p->prio, p->eff_prio);
    kprintf("  created at tick %u, cpu %u ticks, dispatched %u times, %u time slices\n",
            p->create_tick, p->cpu_ticks, p->dispatches, p->quanta);
    if (p->stack_base)
        kprintf("  stack %p - %p (%u bytes) canary %s\n", p->stack_base,
                (uint32_t)p->stack_base + p->stack_size, p->stack_size,
                stack_check(p->stack_base) ? "ok" : "SMASHED");
    kprintf("  heap owned %u bytes, %u message(s) pending\n", mem_owned_by(pid), p->msg_count);
    if (p->state == PR_TERMINATED) kprintf("  exit code %d\n", p->exit_code);
}

static void execute(int argc, char* argv[]) {
    const char* c = argv[0];
    int32_t pid;

    if (!strcmp(c, "help")) cmd_help();
    else if (!strcmp(c, "ps")) proc_print_table();
    else if (!strcmp(c, "programs")) {
        for (int i = 0; programs[i].name; i++)
            kprintf("  %-10s %s\n", programs[i].name, programs[i].help);
    }
    else if (!strcmp(c, "run")) {
        if (argc < 2) { kprintf("usage: run <prog> [prio]\n"); return; }
        const program_t* prog = program_find(argv[1]);
        if (!prog) { kprintf("unknown program '%s' (try: programs)\n", argv[1]); return; }
        uint32_t prio = argc > 2 ? (uint32_t)atoi(argv[2]) : DEFAULT_PRIO;
        pid = proc_create(prog->entry, NULL, 0, prio, prog->name);
        if (pid >= 0) kprintf("started '%s' as pid %d (prio %u)\n", prog->name, pid, proc_get_prio(pid));
    }
    else if (!strcmp(c, "kill")) {
        if (!need_pid(argc, argv, &pid)) return;
        if (pid == getpid()) { kprintf("refusing to kill the shell\n"); return; }
        kprintf(proc_kill(pid) == 0 ? "pid %d terminated\n" : "cannot kill pid %d\n", pid);
    }
    else if (!strcmp(c, "suspend")) {
        if (!need_pid(argc, argv, &pid)) return;
        if (pid == getpid()) { kprintf("refusing to suspend the shell\n"); return; }
        kprintf(proc_suspend(pid) == 0 ? "pid %d suspended\n" : "cannot suspend pid %d (must be READY)\n", pid);
    }
    else if (!strcmp(c, "resume")) {
        if (!need_pid(argc, argv, &pid)) return;
        kprintf(proc_resume(pid) == 0 ? "pid %d resumed\n" : "pid %d is not suspended\n", pid);
    }
    else if (!strcmp(c, "prio")) {
        if (argc < 3 || !need_pid(argc, argv, &pid)) { if (argc < 3) kprintf("usage: prio <pid> <n>\n"); return; }
        if (proc_set_prio(pid, atoi(argv[2])) == 0) kprintf("pid %d priority now %d\n", pid, proc_get_prio(pid));
        else kprintf("cannot change priority of pid %d\n", pid);
    }
    else if (!strcmp(c, "info")) {
        if (need_pid(argc, argv, &pid)) cmd_info(pid);
    }
    else if (!strcmp(c, "reap")) kprintf("reaped %d terminated process(es)\n", proc_reap_all());
    else if (!strcmp(c, "send")) {
        if (argc < 3) { kprintf("usage: send <pid> <number>\n"); return; }
        pid = atoi(argv[1]);
        kprintf(ipc_send(pid, (uint32_t)atoi(argv[2])) == 0 ? "sent to pid %d\n"
                : "send to pid %d failed (no such process or mailbox full)\n", pid);
    }
    else if (!strcmp(c, "sched")) {
        sched_stats_t s;
        sched_get_stats(&s);
        kprintf("Policy: preemptive priority, round-robin within a priority, aging\n");
        kprintf("  quantum %u ticks (%u ms), aging %s every %u ticks, timer %u Hz\n",
                sched_get_quantum(), sched_get_quantum() * 1000 / TIMER_HZ,
                sched_aging_enabled() ? "ON" : "OFF", sched_aging_interval(), TIMER_HZ);
        kprintf("  context switches %u (preemptive %u, voluntary %u), aging boosts %u\n",
                s.context_switches, s.preemptions, s.voluntary, s.aging_boosts);
        kprintf("  uptime %u ticks, idle %u ticks\n", timer_ticks(), s.idle_ticks);
    }
    else if (!strcmp(c, "queue")) sched_print_queue();
    else if (!strcmp(c, "quantum")) {
        if (argc > 1) sched_set_quantum(atoi(argv[1]));
        kprintf("time quantum = %u ticks (%u ms)\n", sched_get_quantum(),
                sched_get_quantum() * 1000 / TIMER_HZ);
    }
    else if (!strcmp(c, "aging")) {
        if (argc > 1) {
            uint32_t iv = argc > 2 ? (uint32_t)atoi(argv[2]) : 0;
            sched_set_aging(strcmp(argv[1], "off") != 0, iv);
        }
        kprintf("aging %s, +1 priority every %u ticks of waiting\n",
                sched_aging_enabled() ? "ON" : "OFF", sched_aging_interval());
    }
    else if (!strcmp(c, "trace")) {
        int on = argc > 1 && !strcmp(argv[1], "on");
        sched_set_trace(on);
        kprintf("context-switch trace %s\n", on ? "ON" : "OFF");
    }
    else if (!strcmp(c, "mem")) {
        mem_stats_t s;
        mem_heap_stats(&s);  print_stats("heap", &s);
        mem_stack_stats(&s); print_stats("stack", &s);
        kprintf("policy: best-fit, split + immediate coalescing, %d-byte aligned, owner-tracked\n", MEM_ALIGN);
    }
    else if (!strcmp(c, "memmap")) mem_dump();
    else if (!strcmp(c, "alloc")) {
        if (argc < 2) { kprintf("usage: alloc <bytes>\n"); return; }
        void* p = kmalloc(atoi(argv[1]));
        if (p) kprintf("allocated %d bytes at %p\n", atoi(argv[1]), p);
        else kprintf("allocation failed\n");
    }
    else if (!strcmp(c, "free")) {
        if (argc < 2) { kprintf("usage: free <hex address>\n"); return; }
        if (kfree((void*)parse_hex(argv[1])) == 0) kprintf("freed\n");
    }
    else if (!strcmp(c, "test")) {
        static char which[8];
        strncpy(which, argc > 1 ? argv[1] : "all", sizeof(which) - 1);
        pid = proc_create(selftest_main, which, 16384, 15, "selftest");
        if (pid >= 0) {
            int failed = proc_join(pid);
            proc_reap(pid);
            kprintf(failed ? "SELF-TEST FAILED\n" : "ALL SELF-TESTS PASSED\n");
        }
    }
    else if (!strcmp(c, "uptime"))
        kprintf("up %u ticks (%u.%02u s)\n", timer_ticks(), timer_ticks() / TIMER_HZ,
                timer_ticks() % TIMER_HZ);
    else kprintf("unknown command '%s' (type 'help')\n", c);
}

void shell_main(void* arg) {
    (void)arg;
    char line[MAX_INPUT];
    char* argv[MAX_ARGS];

    kprintf("Shell running as pid %d (priority %d). Type 'help' for commands.\n\n",
            getpid(), proc_get_prio(getpid()));
    for (;;) {
        kprintf("kacchiOS> ");
        read_line(line, MAX_INPUT);
        int argc = split(line, argv);
        if (argc > 0) execute(argc, argv);
    }
}
