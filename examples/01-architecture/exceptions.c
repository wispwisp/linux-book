#define _GNU_SOURCE
/* Trigger CPU exceptions from user space and see which signal each becomes. */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

static volatile int zero;
static int *volatile low_addr = (int *)16;

// ANCHOR: handler
/* Report the signal, its si_code and the faulting address, then exit. */
static void handler(int sig, siginfo_t *si, void *uc)
{
	(void)uc;
	printf("  %-8s si_code=%d si_addr=%p\n", sigabbrev_np(sig), si->si_code, si->si_addr);
	fflush(stdout);
	_exit(0);
}
// ANCHOR_END: handler

static void de(void)                                                /* #DE, vector 0 */
{
	int q, r;

	/* An explicit idiv: the compiler may not turn it into something else. */
	__asm__ volatile("cltd; idivl %2" : "=a"(q), "=d"(r) : "c"(zero), "a"(1));
	(void)q;
	(void)r;
}
static void bp(void) { __asm__ volatile("int3"); }                  /* #BP, vector 3 */
static void ud(void) { __asm__ volatile("ud2"); }                   /* #UD, vector 6 */
static void gp(void) { __asm__ volatile("hlt"); }                   /* #GP, vector 13 */
static void pf(void) { *low_addr = 1; }                             /* #PF, vector 14 */

static void run(const char *what, void (*fn)(void))
{
	pid_t pid;

	printf("%s\n", what);
	fflush(stdout);
	pid = fork();
	if (pid == 0) {
		struct sigaction sa = { .sa_sigaction = handler, .sa_flags = SA_SIGINFO };
		int sigs[] = { SIGFPE, SIGTRAP, SIGILL, SIGSEGV };

		for (unsigned i = 0; i < sizeof(sigs) / sizeof(sigs[0]); i++)
			sigaction(sigs[i], &sa, NULL);
		fn();
		printf("  no signal\n");
		fflush(stdout);
		_exit(1);
	}
	waitpid(pid, NULL, 0);
}

static long minflt(void)
{
	struct rusage ru;

	getrusage(RUSAGE_SELF, &ru);
	return ru.ru_minflt;
}

int main(void)
{
	// ANCHOR: signals
	run("divide by zero  (#DE)", de);
	run("int3            (#BP)", bp);
	run("ud2             (#UD)", ud);
	run("hlt             (#GP)", gp);
	run("write to 0x10   (#PF)", pf);
	// ANCHOR_END: signals

	// ANCHOR: faults
	/* Legal page faults: the kernel allocates a page on first touch. */
	size_t pages = 4096, psz = (size_t)sysconf(_SC_PAGESIZE);
	char *p = mmap(NULL, pages * psz, PROT_READ | PROT_WRITE,
		       MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (p == MAP_FAILED)
		return 1;
	long before = minflt();
	for (size_t i = 0; i < pages; i++)
		p[i * psz] = 1;
	long first = minflt() - before;
	before = minflt();
	for (size_t i = 0; i < pages; i++)
		p[i * psz] = 2;
	long second = minflt() - before;
	printf("touched %zu pages: %ld page faults first time, %ld second time\n",
	       pages, first, second);
	// ANCHOR_END: faults
	return 0;
}
