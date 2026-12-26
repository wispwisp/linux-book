/*
 * ft_tramp.S - trampolines for minift, a user-space model of ftrace.
 *
 * __fentry__      - what gcc -pg -mfentry calls; a plain return (ftrace_stub).
 * ft_caller       - like ftrace_caller: saves argument registers and calls
 *                   ft_handler(ip, parent_ip, &parent_slot).
 * ft_return       - like return_to_handler: a traced function "returns"
 *                   here, and ft_graph_return() gives the real address back.
 */
	.text

	.globl	__fentry__
	.type	__fentry__, @function
__fentry__:
	ret
	.size	__fentry__, .-__fentry__

	.globl	ft_caller
	.type	ft_caller, @function
ft_caller:
	/* On entry: 0(%rsp) = address after the call site in the traced
	 * function, 8(%rsp) = return address of the traced function. */
	pushq	%rax
	pushq	%rdi
	pushq	%rsi
	pushq	%rdx
	pushq	%rcx
	pushq	%r8
	pushq	%r9
	pushq	%r10
	pushq	%r11
	subq	$8, %rsp		/* keep the stack 16-byte aligned */
	movq	80(%rsp), %rdi		/* ip: just after the 5-byte call */
	subq	$5, %rdi		/* ip: the call site itself */
	leaq	88(%rsp), %rdx		/* where the parent return address lives */
	movq	(%rdx), %rsi		/* parent_ip */
	call	ft_handler
	addq	$8, %rsp
	popq	%r11
	popq	%r10
	popq	%r9
	popq	%r8
	popq	%rcx
	popq	%rdx
	popq	%rsi
	popq	%rdi
	popq	%rax
	ret
	.size	ft_caller, .-ft_caller

	.globl	ft_return
	.type	ft_return, @function
ft_return:
	/* The traced function has just executed "ret"; the return value
	 * is in %rax (and %rdx), the stack is as the caller expects it. */
	pushq	%rax
	pushq	%rdx
	subq	$8, %rsp
	movq	%rax, %rdi		/* return value, for the trace */
	call	ft_graph_return		/* returns the original address */
	movq	%rax, %r11
	addq	$8, %rsp
	popq	%rdx
	popq	%rax
	jmp	*%r11
	.size	ft_return, .-ft_return

	.section .note.GNU-stack,"",@progbits
