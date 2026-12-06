# kacchiOS

A small bare-metal operating system for 32-bit x86, built for the
CSE 3202 (Operating Systems Sessional) lab project at RUET.

kacchiOS runs directly on the hardware (inside QEMU), with no other operating
system underneath. It has three main components: a **memory manager**, a
**process manager** and a **scheduler**. A VGA console, a 100 Hz timer
interrupt and an interactive shell let you use and demonstrate each of them.

## Features

### Memory manager (`memory.c`)
- **Stack allocation:** 32 fixed stack slots of 4 KB each, one per process
- **Heap allocation:** a 128 KB kernel heap with `kmalloc`
- **Stack and heap deallocation:** `free_stack` and `kfree`, with checks for
  invalid pointers and double frees
- **Optimized allocation:** first fit over an explicit free list, splitting of
  large blocks, reuse of freed holes, and merging of free neighbouring blocks
  on both sides
- **Leak checking:** reports any stack or heap memory still in use

### Process manager (`process.c`)
- **Process table:** 32 slots, each holding a Process Control Block (PCB)
- **Process creation:** allocates a stack and builds the initial context
- **State transitions:** `CURRENT`, `READY`, `TERMINATED`, plus `BLOCKED`
- **Process termination:** by returning, by `process_exit`, or by `kill`;
  `reap` returns the stack and table slot to the system
- **Utility functions:** look up a process by PID, get its state, print the
  process table, show which process owns which stack
- **Inter-process communication:** each process has a 4-message mailbox;
  receiving from an empty mailbox blocks the process until a message arrives

### Scheduler (`scheduler.c`, `context_switch.S`, `timer.c`)
- **Policy:** preemptive priority round robin. The highest-priority READY
  process runs; equal priorities take turns in FIFO order.
- **Configurable time quantum:** 1 to 9 timer ticks (default 3, timer at 100 Hz)
- **Aging:** a waiting process gains one priority level every 10 ticks, so a
  low-priority process cannot starve; the boost is removed once it runs
- **Context switch:** registers are saved on the old process's stack and
  restored from the new one's, in assembly

## Building and running

### Requirements

```bash
# Ubuntu / Debian
sudo apt-get install build-essential gcc-multilib qemu-system-x86
```

### Build

```bash
git clone https://github.com/jabin-chan/kacchiOS.git
cd kacchiOS/src
make
```

This produces `src/kernel.elf`.

### Run

All commands are run from `src/`:

| Command           | What it does                                                    |
|-------------------|-----------------------------------------------------------------|
| `make run`        | Run in QEMU with the console in your terminal (no window)       |
| `make run-vga`    | Run with the QEMU VGA window; the terminal also works as input  |
| `make run-curses` | Draw the VGA screen inside your terminal                        |
| `make debug`      | Start QEMU paused, waiting for GDB on port 1234                 |
| `make clean`      | Remove build output                                             |

On boot you should see:

```
kacchiOS 1.0 (i686) booting...
[  OK  ] serial + VGA console
[  OK  ] memory manager: 32 stacks x 4 KB, 128 KB heap
[  OK  ] process manager: 32-slot process table
[  OK  ] scheduler: round robin, quantum 3 ticks, aging on
[  OK  ] timer: 100 Hz
[  OK  ] null process (pid 0) running
```

followed by the `kacchios:~$` prompt. Type `help` to list the commands.

## Shell commands

### Memory

| Command    | Description                                            |
|------------|--------------------------------------------------------|
| `mem`      | Stack and heap usage, and which process owns each stack |
| `malloc N` | Allocate N bytes on the heap; prints a block ID         |
| `free ID`  | Free a block allocated with `malloc`                    |
| `memtest`  | Automatic check of allocation, reuse and merging        |

### Processes

| Command            | Description                                          |
|--------------------|------------------------------------------------------|
| `programs`         | List the programs that can be spawned                |
| `spawn P [PRIO]`   | Create a process running program P (priority 1-9)    |
| `ps`               | Show the process table                               |
| `kill PID`         | Terminate a process                                  |
| `reap`             | Free the stacks of terminated processes              |
| `send PID TEXT`    | Send a message to a process (wakes it if BLOCKED)    |

### Scheduler

| Command          | Description                                        |
|------------------|----------------------------------------------------|
| `run`            | Schedule READY processes until they have finished  |
| `q1` ... `q9`    | Set the time quantum in ticks                      |
| `aging on\|off`  | Turn aging on or off                               |
| `trace on\|off`  | Print every state change as it happens             |

### Demos and other commands

| Command      | Description                                    |
|--------------|------------------------------------------------|
| `demo aging` | Compare a run with aging off and with aging on |
| `demo ipc`   | Automatic check of IPC and the BLOCKED state   |
| `test`       | Run every demo in order                        |
| `clear`      | Clear the screen                               |

### Programs

| Program    | Behaviour                                                     |
|------------|---------------------------------------------------------------|
| `worker`   | Prints its letter 15 times, then exits (pid 1 = A, 2 = B, ...) |
| `hog`      | Stays busy for 200 ticks; use with a high priority            |
| `short`    | Prints one line and exits                                     |
| `receiver` | Waits for messages and prints them; the message `quit` ends it |

## Example session

PIDs count up from 1 after boot, so on a fresh boot the workers below get
PIDs 1-3 and the receiver gets PID 4.

```text
kacchios:~$ spawn worker
kacchios:~$ spawn worker
kacchios:~$ spawn worker
kacchios:~$ trace on
kacchios:~$ run          # round robin: the three letters take turns
kacchios:~$ reap

kacchios:~$ spawn receiver
kacchios:~$ run          # receiver blocks waiting for a message
kacchios:~$ ps           # its state is BLOCKED
kacchios:~$ send 4 hello
kacchios:~$ run          # receiver wakes up and prints "hello"
```

## Project structure

```
kacchiOS/
├── src/
│   ├── boot.S              # Multiboot header and entry point
│   ├── kernel.c            # Kernel startup and the shell (null process)
│   ├── memory.c/.h         # Memory manager
│   ├── process.c/.h        # Process table and process lifecycle
│   ├── scheduler.c/.h      # Priority round-robin scheduler with aging
│   ├── context_switch.S    # Register save/restore between processes
│   ├── timer.c/.h          # 100 Hz timer interrupt
│   ├── ipc.c/.h            # Mailboxes and message passing
│   ├── ipc_test.c          # Automatic IPC test ("demo ipc")
│   ├── tests.c/.h          # Spawnable programs and demos
│   ├── vga.c/.h            # VGA text-mode console
│   ├── serial.c/.h         # COM1 serial driver
│   ├── keyboard.c/.h       # Keyboard and serial input
│   ├── string.c/.h         # String helpers
│   ├── io.h, types.h       # Port I/O and basic types
│   ├── link.ld             # Linker script
│   └── Makefile
├── docs/
│   ├── Checklist.pdf
│   └── Individual_Contribution.pdf
├── video/
│   └── Demo_Video.mp4
└── README.md
```

## Team

Series_22_Section_A_Group_01

| Roll    | Name                     | Component                    |
|---------|--------------------------|------------------------------|
| 2203004 | Nahiyan Ibtee            | Memory manager (core)        |
| 2203021 | Sanjida Esha             | Memory manager (advanced)    |
| 2203001 | Abhishek Chowdhury Dipta | Process manager (core)       |
| 2203029 | Afiujjaman Mursalin      | Process manager (advanced)   |
| 2203008 | Humayra Islam Maysha     | Scheduler (core)             |
| 2203030 | Sadia Farhana            | Scheduler (advanced)         |

See `docs/Individual_Contribution.pdf` for each member's work.

## License

The kacchiOS base was created by Md Farhan Shakib and is released under the
MIT License. See [LICENSE](LICENSE).
