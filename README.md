# kacchiOS: Memory Manager, Process Manager and Scheduler

Team: `Series_XX_Section_X_Group_XX`  *(replace with your team name)*

This is kacchiOS, extended from the base repository
([farhan-shakib/kacchiOS](https://github.com/farhan-shakib/kacchiOS)). The
base could boot, print over serial and run one null process. We added
three kernel components:

| Component | Files | Summary |
|---|---|---|
| Memory manager | `memory.c/.h` | Heap (`kmalloc`/`kfree`) and stack (`stack_alloc`/`stack_free`) allocation. Best-fit, block splitting, immediate coalescing, 16-byte alignment, per-process ownership, automatic reclaim when a process ends, stack-overflow canary |
| Process manager | `process.c/.h`, `ipc.c/.h` | 16-entry process table (PCB), creation, a validated state machine with 7 states, termination by kill/exit/return, utility functions, message-passing IPC |
| Scheduler | `scheduler.c/.h`, `ctxsw.S` | Preemptive priority scheduling with round-robin inside a priority level, configurable time quantum, aging, assembly context switch, driven by a 100 Hz timer interrupt |

Supporting code: `arch.c/.h` + `isr.S` (GDT, IDT, PIC, PIT timer interrupt),
`kprintf.c/.h` (formatted output), `shell.c/.h` (interactive shell),
`programs.c/.h` (demo programs and 54 automated self-tests).

## Build and run

```bash
sudo apt-get install build-essential qemu-system-x86 gcc-multilib
cd src
make clean && make
make run            # serial console in your terminal; Ctrl+C quits QEMU
```

At the prompt, type `help`. The quickest way to see every feature checked
is the built-in test suite:

```
kacchiOS> test all
...
== Result: 54 passed, 0 failed ==
ALL SELF-TESTS PASSED
```

`test mem`, `test proc`, `test sched` and `test ipc` run one group at a time.

## Boot sequence

```
boot.S -> kmain(): serial_init -> arch_init (GDT, IDT, PIC, PIT 100 Hz)
                -> mem_init -> proc_init (kmain itself becomes pid 0 "null")
                -> sched_init -> proc_create(shell, prio 20)
                -> null loop: sti; hlt
```

## 1. Memory manager (`memory.c`)

Memory after the kernel image is split into two regions:

```
__kernel_end ─┬─ HEAP   4 MB   kmalloc / kfree        (low part of a block handed out)
              └─ STACKS 2 MB   stack_alloc / free     (high part handed out, top-down)
```

* Every block starts with a 16-byte header: `magic`, `size`, `owner pid`, `next`.
* Free blocks sit on an **address-sorted free list**.
* **Best-fit** allocation: the smallest free block that fits is chosen,
  and an exact fit stops the search early. Leftover space of at least 32 bytes
  is split off as a new free block.
* **Immediate coalescing**: `kfree` merges a block with free neighbours
  on both sides, so free space never fragments into adjacent pieces.
* **Ownership**: each used block records the PID that allocated it. When a
  process terminates, `mem_free_owner(pid)` walks the heap and frees
  everything it leaked. Its stack is freed as well.
* **Safety**: invalid and double frees are detected by the magic number
  and rejected. A canary word at the bottom of every stack is checked at
  each context switch to detect stack overflow.

API: `kmalloc`, `kcalloc`, `kfree`, `kmalloc_owner`, `mem_free_owner`,
`mem_owned_by`, `stack_alloc`, `stack_free`, `stack_check`,
`mem_heap_stats`, `mem_stack_stats`, `mem_dump`.

## 2. Process manager (`process.c`, `ipc.c`)

**Process table**: `pcb_t proctab[16]`. Each PCB holds the state, pid,
parent, name, base and effective priority, saved stack pointer, stack
base and size, entry function and argument, creation tick, CPU ticks,
wake-up tick, dispatch and time-slice counters, exit code, and an
8-slot message queue.

**States**: `CURRENT`, `READY` and `TERMINATED` are required. `WAITING`,
`SLEEPING` and `SUSPENDED` are the bonus states (plus `FREE` for an empty slot).

```
 (FREE) --create--> READY <-------------------------------+
                     |  ^                                 |
            dispatch |  | preempt / yield                 | wake-up / message
                     v  |                                 |
                   CURRENT --sleep--> SLEEPING -----------+
                     |  |---receive-> WAITING ------------+
                     |  +---suspend-> SUSPENDED --resume--> READY
                     v
                 TERMINATED --reap--> (FREE)
```

Every transition goes through `proc_set_state()`, which checks it
against a transition table and rejects illegal moves such as
READY to WAITING.

* **Creation**: `proc_create(entry, arg, stack_size, prio, name)` finds a
  slot, allocates a stack, and builds an initial stack frame identical to
  one saved by `ctxsw`. The first switch to the process therefore
  "returns" into `entry(arg)`. If the entry function returns, it lands in
  a trampoline that calls `proc_exit(0)`.
* **Termination**: `proc_kill(pid)` and `proc_exit(code)` remove the process
  from the ready queue, reclaim its heap blocks and stack, and mark it
  TERMINATED. If the process killed itself, the scheduler switches away
  immediately. `proc_reap` returns the slot to FREE, and terminated
  slots are recycled automatically when the table is full.
* **Utility functions**: `getpid`, `getppid`, `proc_exists`, `proc_get`,
  `proc_get_state`, `proc_get_name`, `proc_get_prio`, `proc_set_prio`,
  `proc_get_cputime`, `proc_find`, `proc_count`, `proc_join`,
  `proc_print_table`.
* **IPC (bonus)**: each process has a FIFO mailbox of 8 messages.
  `ipc_send` does not block and wakes a WAITING receiver, which preempts
  the sender if it has higher priority. `ipc_receive` blocks in the
  WAITING state, and `ipc_try_receive` returns immediately.

## 3. Scheduler (`scheduler.c`, `ctxsw.S`)

**Policy**

1. The READY process with the highest *effective* priority runs.
2. Processes with equal priority take turns (**round-robin**), each
   running for one **time quantum** (default 5 ticks = 50 ms). Change it
   at run time with `quantum <n>` / `sched_set_quantum()`.
3. A process that becomes READY with a higher priority **preempts** the
   running process immediately. The preempted process keeps the unused
   part of its quantum and goes back to the front of the queue.
4. **Aging (bonus)**: every aging interval (default 10 ticks), each READY
   process gains +1 effective priority, up to 40. The boost is dropped when
   its time slice ends or it blocks. Without aging, a priority-3 process
   behind a busy priority-8 process gets 0 CPU ticks. With aging it gets
   CPU time; the self-test checks this.
5. The null process (pid 0, priority 0) runs only when nothing else can,
   and halts the CPU until the next interrupt.

**Context switch**: `ctxsw(&old->saved_sp, new->saved_sp)` pushes `ebp`,
`eflags` and all general registers onto the old process's stack, saves
`esp`, loads the new process's `esp`, and pops its registers. `eflags` is part
of the saved context, so each process keeps its own interrupt-enable state.
The timer stub (`irq0_stub`: `pusha` → `timer_isr` → `popa` → `iret`) can
call the scheduler directly. A preempted process later resumes inside its
own interrupt frame and returns from it with `iret`.

## Shell commands

| Command | What it shows |
|---|---|
| `ps`, `info <pid>` | process table: state, base/effective priority, CPU time, stack, heap owned, pending messages |
| `run <prog> [prio]`, `programs` | start `counter`, `hog`, `leaker`, `echo`, `sleeper`, `pingpong` |
| `kill`, `suspend`, `resume`, `prio`, `reap` | termination and state transitions |
| `send <pid> <n>` | IPC |
| `sched`, `queue`, `quantum [n]`, `aging on/off [n]`, `trace on/off` | scheduler settings, statistics, ready queue, live context-switch trace |
| `mem`, `memmap`, `alloc <n>`, `free <addr>` | allocator statistics and block map |
| `test [mem/proc/sched/ipc/all]` | 54 automated checks |

### Suggested demo-video script

```
test all                    # everything at once
run counter                 # SLEEPING <-> READY, exits by itself
run echo 12 ; send <pid> 77 # WAITING -> READY via IPC
run leaker ; mem            # leaked memory reclaimed on exit
run hog 6 ; run hog 6       # round-robin between equal priorities
trace on ; trace off        # watch the context switches
suspend <pid> ; resume <pid> # SUSPENDED state (on a running hog)
quantum 2 ; quantum 10      # configurable quantum
aging off / aging on        # starvation vs. aging (see 'test sched')
kill <pid> ; ps ; reap      # termination
```

## Testing without QEMU (`src/tests/host/`)

`tests/host/build.sh` builds the same kernel sources as a 32-bit Linux
program. Only the hardware layer is swapped: SIGALRM stands in for the PIT
interrupt, the EFLAGS.ID bit for EFLAGS.IF, and stdin/stdout for COM1. The
real `ctxsw.S`, memory manager, process manager, scheduler and shell run
unchanged.

```bash
cd src/tests/host && ./build.sh && python3 feed.py "test all"
```

## Project layout

```
src/
  boot.S  link.ld  kernel.c          boot + kmain (null process)
  arch.c/.h  isr.S                   GDT, IDT, PIC, PIT, interrupt stubs
  ctxsw.S                            context switch
  memory.c/.h                        memory manager
  process.c/.h  ipc.c/.h             process manager + IPC
  scheduler.c/.h                     scheduler
  shell.c/.h  programs.c/.h          shell, demo programs, self-tests
  kprintf.c/.h serial.c/.h string.c/.h io.h types.h
  tests/host/                        host test harness
  Makefile
docs/  Checklist.pdf  Project_Report.pdf  Individual_Contribution.pdf
video/ Demo_Video.mp4
```
