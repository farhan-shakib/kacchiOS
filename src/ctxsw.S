.section .text
.global ctxsw
ctxsw:
    pushl %ebp
    movl  %esp, %ebp
    pushfl
    pushal

    movl  8(%ebp), %eax         
    movl  %esp, (%eax)          
    movl  12(%ebp), %esp       

    popal
    popfl
    popl  %ebp
    ret

.section .note.GNU-stack,"",@progbits
