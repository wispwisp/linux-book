// privileged.c - what happens when user space tries to act like the kernel.
#define _GNU_SOURCE
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static void try(const char *what, void (*fn)(void))
{
	pid_t pid = fork();

	if (pid == 0) {
		fn();
		_exit(0);
	}
	int status;
	waitpid(pid, &status, 0);
	if (WIFSIGNALED(status))
		printf("%-36s -> killed by SIG%s\n", what, sigabbrev_np(WTERMSIG(status)));
	else
		printf("%-36s -> exited %d\n", what, WEXITSTATUS(status));
}

// ANCHOR: tries
static void do_hlt(void)    { __asm__ volatile ("hlt"); }
static void do_cli(void)    { __asm__ volatile ("cli"); }
static void do_wrmsr(void)  { __asm__ volatile ("wrmsr" : : "c" (0xc0000082), "a" (0), "d" (0)); }
static void do_read_kernel(void)
{
	// An address in the kernel half: user mode may never touch it.
	volatile unsigned long *p = (unsigned long *)0xffff888000000000UL;
	(void)*p;
}

int main(void)
{
	try("hlt (stop the CPU)", do_hlt);
	try("cli (disable interrupts)", do_cli);
	try("wrmsr MSR_LSTAR", do_wrmsr);
	try("read 0xffff888000000000", do_read_kernel);
	return 0;
}
// ANCHOR_END: tries
