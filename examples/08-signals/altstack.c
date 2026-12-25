// altstack: a SIGSEGV handler for stack overflow works only on an alternate stack.
// Usage: altstack [alt|noalt]
#define _GNU_SOURCE
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

/* Append "0x<hex>" to buf; snprintf() is not on the async-signal-safe list. */
static char *put_hex(char *buf, unsigned long v)
{
	char tmp[16];
	int n = 0;

	*buf++ = '0';
	*buf++ = 'x';
	do {
		tmp[n++] = "0123456789abcdef"[v & 15];
		v >>= 4;
	} while (v);
	while (n)
		*buf++ = tmp[--n];
	return buf;
}

static void on_segv(int sig, siginfo_t *si, void *uc)
{
	char msg[96], *p = msg;
	int local;

	(void)sig; (void)uc;
	memcpy(p, "SIGSEGV at ", 11);
	p = put_hex(p + 11, (unsigned long)si->si_addr);
	memcpy(p, ", handler runs at ", 18);
	p = put_hex(p + 18, (unsigned long)&local);
	*p++ = '\n';
	if (write(STDOUT_FILENO, msg, p - msg) < 0)   /* write(2) is async-signal-safe */
		_exit(1);
	_exit(42);
}

static int recurse(int depth)
{
	volatile char pad[256];

	pad[0] = (char)depth;
	if (depth < 0)          /* never true; keeps the compiler quiet */
		return 0;
	return recurse(depth + 1) + pad[0];
}

int main(int argc, char **argv)
{
	int use_alt = !(argc > 1 && !strcmp(argv[1], "noalt"));
	struct sigaction sa = { .sa_sigaction = on_segv, .sa_flags = SA_SIGINFO };
	int status;

	if (fork() == 0) {
		struct rlimit rl = { 1 << 20, 1 << 20 };   /* 1 MiB stack: overflow fast */

		setrlimit(RLIMIT_STACK, &rl);
		if (use_alt) {
			stack_t ss = { .ss_sp = malloc(SIGSTKSZ), .ss_size = SIGSTKSZ };

			sigaltstack(&ss, NULL);
			sa.sa_flags |= SA_ONSTACK;
			printf("alternate stack at %p, %zu bytes\n", ss.ss_sp, ss.ss_size);
			fflush(stdout);
		}
		sigaction(SIGSEGV, &sa, NULL);
		return recurse(0);
	}
	wait(&status);
	if (WIFEXITED(status))
		printf("child exited with %d (the handler ran)\n", WEXITSTATUS(status));
	else
		printf("child killed by signal %d (%s)\n", WTERMSIG(status),
		       sigabbrev_np(WTERMSIG(status)));
	return 0;
}
