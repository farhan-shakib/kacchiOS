/* isr.S - Interrupt entry stubs and GDT reload */

.section .text

/* void gdt_flush(struct table_ptr *p) : load GDT and reload segment registers */
.global gdt_flush
gdt_flush:
    movl 4(%esp), %eax
    lgdt (%eax)
    ljmp $0x08, $1f             /* far jump reloads CS */
1:  movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs
    movw %ax, %ss
    ret

/* ---- CPU exceptions 0..31 ----
 * Every stub leaves the same frame: [vector][error code][eip]...
 * Exceptions without a CPU error code push a dummy 0. */
.macro EXC_NOERR n
exc_\n:
    pushl $0
    pushl $\n
    jmp exc_common
.endm

.macro EXC_ERR n
exc_\n:
    pushl $\n
    jmp exc_common
.endm

EXC_NOERR 0
EXC_NOERR 1
EXC_NOERR 2
EXC_NOERR 3
EXC_NOERR 4
EXC_NOERR 5
EXC_NOERR 6
EXC_NOERR 7
EXC_ERR   8
EXC_NOERR 9
EXC_ERR   10
EXC_ERR   11
EXC_ERR   12
EXC_ERR   13
EXC_ERR   14
EXC_NOERR 15
EXC_NOERR 16
EXC_ERR   17
EXC_NOERR 18
EXC_NOERR 19
EXC_NOERR 20
EXC_ERR   21
EXC_NOERR 22
EXC_NOERR 23
EXC_NOERR 24
EXC_NOERR 25
EXC_NOERR 26
EXC_NOERR 27
EXC_NOERR 28
EXC_ERR   29
EXC_ERR   30
EXC_NOERR 31

exc_common:
    cld
    call exception_handler      /* (vector, error, eip) - never returns */
1:  cli
    hlt
    jmp 1b

.section .data
.global exception_stubs
exception_stubs:
    .long exc_0,  exc_1,  exc_2,  exc_3,  exc_4,  exc_5,  exc_6,  exc_7
    .long exc_8,  exc_9,  exc_10, exc_11, exc_12, exc_13, exc_14, exc_15
    .long exc_16, exc_17, exc_18, exc_19, exc_20, exc_21, exc_22, exc_23
    .long exc_24, exc_25, exc_26, exc_27, exc_28, exc_29, exc_30, exc_31

.section .text

/* ---- IRQ0: PIT timer ----
 * Save all general registers on the current process's stack, run the
 * C handler (which may call resched() and switch to another process),
 * and when this process is eventually switched back in, restore and iret. */
.global irq0_stub
irq0_stub:
    pushal
    cld
    call timer_isr
    popal
    iret

/* Other (masked) hardware IRQs: acknowledge and ignore */
.global irq_master_stub
irq_master_stub:
    pushl %eax
    movb $0x20, %al
    outb %al, $0x20
    popl %eax
    iret

.global irq_slave_stub
irq_slave_stub:
    pushl %eax
    movb $0x20, %al
    outb %al, $0xA0
    outb %al, $0x20
    popl %eax
    iret

.global ignore_stub
ignore_stub:
    iret

.section .note.GNU-stack,"",@progbits
