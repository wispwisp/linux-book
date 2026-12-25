// clobber.c - show what the SYSCALL instruction does to rcx and r11.
#include <stdio.h>
#include <sys/syscall.h>

int main(void)
{
	unsigned long rcx, r11, ret, after, flags;

	// ANCHOR: asm
	__asm__ volatile (
		"pushfq\n\t"
		"popq %[flags]\n\t"             // rflags before the call
		"movq $0x1111, %%rcx\n\t"       // fill rcx and r11 with markers
		"movq $0x2222, %%r11\n\t"
		"syscall\n\t"
		"1:\n\t"
		"movq %%r11, %[r11]\n\t"        // what the CPU left in r11
		"leaq 1b(%%rip), %[after]\n\t"  // address right after SYSCALL
		: "=a" (ret), "=c" (rcx), [r11] "=r" (r11),
		  [after] "=r" (after), [flags] "=r" (flags)
		: "a" ((long)SYS_getppid)
		: "r11", "memory");
	// ANCHOR_END: asm

	printf("getppid()     = %lu\n", ret);
	printf("rcx           = %#lx\n", rcx);
	printf("label 1:      = %#lx\n", after);
	printf("r11           = %#lx\n", r11);
	printf("rflags before = %#lx\n", flags);
	// rcx must hold the return address, r11 must no longer hold the marker
	return !(rcx == after && r11 != 0x2222);
}
