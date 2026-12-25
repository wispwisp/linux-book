// raw_syscall.c - issue system calls by hand: inline asm, syscall(2), libc.
#define _GNU_SOURCE
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

// ANCHOR: raw3
// Up to three arguments: rax = number, rdi/rsi/rdx = args.
// The kernel returns the result in rax; SYSCALL itself clobbers rcx and r11.
static long raw_syscall3(long nr, long a1, long a2, long a3)
{
	long ret;

	__asm__ volatile ("syscall"
			  : "=a" (ret)
			  : "a" (nr), "D" (a1), "S" (a2), "d" (a3)
			  : "rcx", "r11", "memory");
	return ret;
}
// ANCHOR_END: raw3

int main(void)
{
	static const char msg[] = "hello from raw syscall\n";

	// ANCHOR: calls
	long n = raw_syscall3(SYS_write, 1, (long)msg, sizeof(msg) - 1);
	printf("raw write        -> %ld\n", n);

	printf("raw getpid       -> %ld\n", raw_syscall3(SYS_getpid, 0, 0, 0));
	printf("libc getpid()    -> %d\n", getpid());

	// A bad file descriptor: the kernel returns -EBADF in rax.
	n = raw_syscall3(SYS_write, 42, (long)msg, 1);
	printf("raw write(42)    -> %ld (-EBADF = %d)\n", n, -EBADF);

	// The same through libc: -1 and errno.
	errno = 0;
	n = syscall(SYS_write, 42, msg, 1);
	printf("syscall(write,42)-> %ld, errno=%d (%s)\n", n, errno, strerror(errno));

	// A number past the end of the table: -ENOSYS.
	n = raw_syscall3(1000, 0, 0, 0);
	printf("raw syscall 1000 -> %ld (-ENOSYS = %d)\n", n, -ENOSYS);
	// ANCHOR_END: calls
	return 0;
}
