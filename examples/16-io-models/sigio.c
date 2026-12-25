/*
 * sigio: signal-driven I/O. The read end of a pipe gets O_ASYNC and an
 * owner; every write by the child makes the kernel send a signal with
 * the descriptor and the band in siginfo.
 */
#define _GNU_SOURCE
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>

static volatile sig_atomic_t got, fd_seen, code_seen;

static void handler(int sig, siginfo_t *si, void *ctx)
{
	(void)sig;
	(void)ctx;
	got++;
	fd_seen = si->si_fd;
	code_seen = si->si_code;
}

int main(void)
{
	struct sigaction sa = { .sa_sigaction = handler, .sa_flags = SA_SIGINFO };
	sigset_t block, old;
	char buf[16];
	int p[2], i;

	if (pipe(p) < 0)
		return 1;
	sigaction(SIGIO, &sa, NULL);
	sigemptyset(&block);
	sigaddset(&block, SIGIO);
	sigprocmask(SIG_BLOCK, &block, &old);

	// ANCHOR: setup
	fcntl(p[0], F_SETOWN, getpid());	/* who gets the signal */
	fcntl(p[0], F_SETSIG, SIGIO);		/* fill si_fd and si_band */
	fcntl(p[0], F_SETFL, fcntl(p[0], F_GETFL) | O_ASYNC | O_NONBLOCK);
	// ANCHOR_END: setup

	if (fork() == 0) {
		for (i = 0; i < 3; i++) {
			usleep(50 * 1000);
			if (write(p[1], "ping", 4) != 4)
				return 1;
		}
		return 0;
	}
	close(p[1]);
	for (i = 0; i < 3; i++) {
		sigsuspend(&old);	/* sleep until SIGIO arrives */
		printf("SIGIO #%d: si_fd %d, si_code %s, read %zd bytes\n", (int)got,
		       (int)fd_seen, code_seen == POLL_IN ? "POLL_IN" : "other",
		       read(p[0], buf, sizeof(buf)));
	}
	wait(NULL);
	return 0;
}
