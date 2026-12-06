/* tests.h - Programs and demos */
#ifndef TESTS_H
#define TESTS_H

void caption(const char* text);
void print_hex(unsigned int n);
void print_dec(unsigned int n);

void run_until_done(void);
void print_programs(void);
int  spawn_program(const char* name, int priority);

void demo_memory(void);
void demo_run(void);
void demo_aging(void);
void demo_ipc(void);
void demo_all(void);

#endif
