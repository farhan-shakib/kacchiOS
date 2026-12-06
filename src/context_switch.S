/* context_switch(old, new): save old's registers, load new's.
 * stack_ptr is at offset 8 in the PCB.
 */
.section .text
.global context_switch

context_switch:
	movl 8(%esp), %eax
	testl %eax, %eax
	je .return

	cmpl $0, 8(%eax)
	je .return

	/* Save registers */
	pushal

	movl 36(%esp), %eax
	testl %eax, %eax
	je .load_new
	movl %esp, 8(%eax)

.load_new:
	movl 40(%esp), %eax

	/* Load the new stack */
	movl 8(%eax), %esp

	/* Restore registers and jump into the new process */
	popal
	ret

.return:
	ret

.section .note.GNU-stack,"",@progbits
