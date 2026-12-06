/* arch.h - x86 CPU setup: GDT, IDT, PIC, PIT timer, interrupt control */
#ifndef ARCH_H
#define ARCH_H

#include "types.h"

#define TIMER_HZ 100              /* PIT fires 100 times a second (1 tick = 10 ms) */

void arch_init(void);             /* GDT + IDT + PIC remap + PIT, interrupts still off */
uint32_t timer_ticks(void);       /* ticks since boot */

/* ---- Interrupt control (used for kernel critical sections) ---- */
static inline uint32_t irq_save(void) {
    uint32_t flags;
    __asm__ volatile ("pushfl; popl %0; cli" : "=r"(flags) : : "memory");
    return flags;
}

static inline void irq_restore(uint32_t flags) {
    if (flags & 0x200) __asm__ volatile ("sti" : : : "memory");
}

static inline void irq_enable(void)  { __asm__ volatile ("sti" : : : "memory"); }
static inline void irq_disable(void) { __asm__ volatile ("cli" : : : "memory"); }
static inline void cpu_halt(void)    { __asm__ volatile ("hlt"); }

#endif
