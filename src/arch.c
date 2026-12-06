/* arch.c - GDT, IDT, 8259 PIC and 8253 PIT setup
 *
 * The scheduler needs a periodic timer interrupt to preempt processes
 * when their time quantum runs out. This file prepares the CPU for that:
 *   1. our own flat GDT (so we know the code/data selectors),
 *   2. an IDT with handlers for CPU exceptions and hardware IRQs,
 *   3. the PIC remapped to vectors 0x20-0x2F with only IRQ0 (timer) unmasked,
 *   4. the PIT programmed to fire TIMER_HZ times a second.
 */
#include "arch.h"
#include "io.h"
#include "kprintf.h"
#include "scheduler.h"

/* ---------------- GDT ---------------- */
struct gdt_entry {
    uint16_t limit_low, base_low;
    uint8_t  base_mid, access, gran, base_high;
} __attribute__((packed));

struct table_ptr {
    uint16_t limit;
    uint32_t base;
} __attribute__((packed));

static struct gdt_entry gdt[3];

static void gdt_set(int i, uint8_t access, uint8_t gran) {
    gdt[i].limit_low = 0xFFFF;
    gdt[i].base_low  = 0;
    gdt[i].base_mid  = 0;
    gdt[i].access    = access;
    gdt[i].gran      = gran;      /* 4 KB granularity, 32-bit, limit 0xF */
    gdt[i].base_high = 0;
}

extern void gdt_flush(struct table_ptr* p);   /* isr.S */

/* ---------------- IDT ---------------- */
struct idt_entry {
    uint16_t off_low, selector;
    uint8_t  zero, type_attr;
    uint16_t off_high;
} __attribute__((packed));

static struct idt_entry idt[256];

static void idt_set(int vec, void (*handler)(void)) {
    uint32_t a = (uint32_t)handler;
    idt[vec].off_low   = a & 0xFFFF;
    idt[vec].selector  = 0x08;
    idt[vec].zero      = 0;
    idt[vec].type_attr = 0x8E;    /* present, ring 0, 32-bit interrupt gate */
    idt[vec].off_high  = a >> 16;
}

/* Assembly stubs from isr.S */
extern void (*exception_stubs[32])(void);
extern void irq0_stub(void);
extern void irq_master_stub(void);
extern void irq_slave_stub(void);
extern void ignore_stub(void);

static const char* exception_names[32] = {
    "Divide error", "Debug", "NMI", "Breakpoint", "Overflow", "Bound range",
    "Invalid opcode", "Device not available", "Double fault",
    "Coprocessor overrun", "Invalid TSS", "Segment not present",
    "Stack fault", "General protection fault", "Page fault", "Reserved",
    "x87 FP error", "Alignment check", "Machine check", "SIMD FP error",
    "Virtualization", "Control protection", "Reserved", "Reserved",
    "Reserved", "Reserved", "Reserved", "Reserved", "Reserved", "Reserved",
    "Security", "Reserved"
};

/* Called from the exception stubs. A CPU exception is fatal here. */
void exception_handler(uint32_t vector, uint32_t error, uint32_t eip) {
    kprintf("\n*** KERNEL PANIC: CPU exception %u (%s), error=%x, eip=%p, pid %d ***\n",
            vector, vector < 32 ? exception_names[vector] : "?", error, eip,
            sched_current_pid());
    for (;;) { irq_disable(); cpu_halt(); }
}

/* ---------------- PIC ---------------- */
#define PIC1_CMD 0x20
#define PIC1_DAT 0x21
#define PIC2_CMD 0xA0
#define PIC2_DAT 0xA1

static void pic_remap(void) {
    outb(PIC1_CMD, 0x11); outb(PIC2_CMD, 0x11);   /* init, expect ICW4 */
    outb(PIC1_DAT, 0x20); outb(PIC2_DAT, 0x28);   /* vector offsets */
    outb(PIC1_DAT, 0x04); outb(PIC2_DAT, 0x02);   /* cascade wiring */
    outb(PIC1_DAT, 0x01); outb(PIC2_DAT, 0x01);   /* 8086 mode */
    outb(PIC1_DAT, 0xFE);                         /* unmask only IRQ0 */
    outb(PIC2_DAT, 0xFF);
}

/* ---------------- PIT ---------------- */
static volatile uint32_t ticks = 0;

uint32_t timer_ticks(void) { return ticks; }

static void pit_init(uint32_t hz) {
    uint32_t divisor = 1193182 / hz;
    outb(0x43, 0x36);                     /* channel 0, lo/hi, mode 3 */
    outb(0x40, divisor & 0xFF);
    outb(0x40, (divisor >> 8) & 0xFF);
}

/* Called from irq0_stub with interrupts disabled. */
void timer_isr(void) {
    ticks++;
    outb(PIC1_CMD, 0x20);       /* EOI first: we may context-switch away below */
    sched_tick(ticks);
}

void arch_init(void) {
    struct table_ptr p;

    gdt_set(0, 0, 0);
    gdt_set(1, 0x9A, 0xCF);     /* 0x08: kernel code */
    gdt_set(2, 0x92, 0xCF);     /* 0x10: kernel data */
    gdt[0].limit_low = 0; gdt[0].gran = 0;
    p.limit = sizeof(gdt) - 1;
    p.base  = (uint32_t)gdt;
    gdt_flush(&p);

    for (int i = 0; i < 256; i++) idt_set(i, ignore_stub);
    for (int i = 0; i < 32; i++)  idt_set(i, exception_stubs[i]);
    idt_set(0x20, irq0_stub);
    for (int i = 0x21; i < 0x28; i++) idt_set(i, irq_master_stub);
    for (int i = 0x28; i < 0x30; i++) idt_set(i, irq_slave_stub);
    p.limit = sizeof(idt) - 1;
    p.base  = (uint32_t)idt;
    __asm__ volatile ("lidt (%0)" : : "r"(&p) : "memory");

    pic_remap();
    pit_init(TIMER_HZ);
}
