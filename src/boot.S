/* boot.S - Entry point: set up a stack, then call kmain() */
.section .multiboot
.align 4
.long 0x1BADB002                    /* Multiboot header, so QEMU/GRUB can load us */
.long 0x00000000
.long -(0x1BADB002 + 0x00000000)

.section .bss
.align 16
stack_bottom:
    .skip 16384
stack_top:

.section .text
.global start
.extern kmain

start:
    cli
    mov $stack_top, %esp

    /* Clear .bss so globals start at 0 */
    mov $__bss_start, %edi
    mov $__bss_end, %ecx
    sub %edi, %ecx
    xor %al, %al
    rep stosb

    call kmain

.halt:
    cli
    hlt
    jmp .halt
