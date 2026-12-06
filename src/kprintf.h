/* kprintf.h - Minimal formatted output over the serial console */
#ifndef KPRINTF_H
#define KPRINTF_H

#include "types.h"

/*
 * Supported: %d %i %u %x %X %p %s %c %%
 * Flags: '-' (left justify), '0' (zero pad), width (e.g. %-12s, %08x)
 * Output of one call is printed atomically (interrupts are held off
 * while the formatted line is written), so lines from different
 * processes never interleave mid-line.
 */
int kprintf(const char* fmt, ...);
int ksnprintf(char* buf, size_t size, const char* fmt, ...);

#endif
