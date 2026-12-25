// A thread with a 64 KiB stack recurses until it hits the guard page.
// The SIGSEGV handler runs on an alternate stack and reports the fault address.
#define _GNU_SOURCE
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static char *stack_lo;            // lowest usable address of the thread stack
static size_t guard;

static void on_segv(int sig, siginfo_t *si, void *ctx)
{
	(void)sig; (void)ctx;
	char buf[200];
	char *a = si->si_addr;
	int n = snprintf(buf, sizeof(buf), "SIGSEGV at %p: %s\n", (void *)a,
			 (a < stack_lo && a >= stack_lo - guard) ? "inside the guard page"
								 : "outside the guard page");
	if (write(1, buf, n) < 0)
		_exit(2);
	_exit(0);
}

static int recurse(int depth)
{
	volatile char pad[1024];                  // 1 KiB per frame
	pad[0] = (char)depth;
	if (depth == -1)                          // never true; keeps -Winfinite-recursion quiet
		return 0;
	return recurse(depth + 1) + pad[0];
}

static void *worker(void *arg)
{
	(void)arg;
	static char altstack[64 * 1024];          // the thread's own stack is full
	stack_t ss = { .ss_sp = altstack, .ss_size = sizeof(altstack) };
	sigaltstack(&ss, NULL);                   // per-thread: set in the thread itself

	pthread_attr_t a;
	void *addr;
	size_t size;
	pthread_getattr_np(pthread_self(), &a);
	pthread_attr_getstack(&a, &addr, &size);
	pthread_attr_getguardsize(&a, &guard);
	stack_lo = addr;
	printf("stack %p - %p, guard %p - %p\n", addr, (char *)addr + size,
	       (void *)(stack_lo - guard), addr);
	fflush(stdout);
	return (void *)(long)recurse(0);
}

int main(void)
{
	struct sigaction sa = { .sa_sigaction = on_segv, .sa_flags = SA_SIGINFO | SA_ONSTACK };
	sigaction(SIGSEGV, &sa, NULL);

	pthread_attr_t attr;
	pthread_attr_init(&attr);
	pthread_attr_setstacksize(&attr, 64 * 1024);
	pthread_t t;
	pthread_create(&t, &attr, worker, NULL);
	pthread_join(t, NULL);
	return 1;
}
