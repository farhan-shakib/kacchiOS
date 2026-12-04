/* programs.h - Demo programs and the automated self-test suite */
#ifndef PROGRAMS_H
#define PROGRAMS_H

#include "process.h"

typedef struct {
    const char*  name;
    proc_entry_t entry;
    const char*  help;
} program_t;

extern const program_t programs[];
const program_t* program_find(const char* name);

void selftest_main(void* arg);   /* arg: "mem" "proc" "sched" "ipc" or "all" */

#endif
