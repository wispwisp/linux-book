// rtqueue: real-time signals are queued, and the queue is limited by
// RLIMIT_SIGPENDING, which counts pending signals of the whole user.
#define _GNU_SOURCE
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/resource.h>
#include <unistd.h>

static volatile sig_atomic_t delivered, last_value;

static void handler(int sig, siginfo_t *si, void *uc)
{
	(void)sig; (void)uc;
	delivered++;
	last_value = si->si_value.sival_int;
}

/* Read "SigQ: <queued>/<limit>" from our status file. */
static long sigq(void)
{
	char line[128];
	long n = -1;
	FILE *f = fopen("/proc/self/status", "r");

	while (fgets(line, sizeof(line), f))
		if (sscanf(line, "SigQ: %ld/", &n) == 1)
			break;
	fclose(f);
	return n;
}

int main(void)
{
	struct sigaction sa = { .sa_sigaction = handler, .sa_flags = SA_SIGINFO };
	struct rlimit rl;
	sigset_t set;
	long base = sigq();
	int ok = 0, again = 0;

	/* Allow only 5 more pending signals for this user. */
	getrlimit(RLIMIT_SIGPENDING, &rl);
	rl.rlim_cur = base + 5;
	setrlimit(RLIMIT_SIGPENDING, &rl);
	printf("SigQ before: %ld pending for this uid, limit set to %ld\n",
	       base, (long)rl.rlim_cur);

	sigaction(SIGRTMIN, &sa, NULL);
	sigemptyset(&set);
	sigaddset(&set, SIGRTMIN);
	sigprocmask(SIG_BLOCK, &set, NULL);

	for (int i = 1; i <= 8; i++) {
		union sigval v = { .sival_int = i };

		if (sigqueue(getpid(), SIGRTMIN, v) == 0)
			ok++;
		else if (errno == EAGAIN)
			again++;
	}
	printf("sigqueue x8: %d queued, %d failed with EAGAIN\n", ok, again);

	/* kill() may not fail with EAGAIN: the signal is set, its siginfo is lost. */
	printf("kill(SIGRTMIN) over the limit: %s\n",
	       kill(getpid(), SIGRTMIN) == 0 ? "returns 0" : strerror(errno));
	printf("SigQ now: %ld\n", sigq());

	sigprocmask(SIG_UNBLOCK, &set, NULL);
	printf("after unblocking: handler ran %d times, last value %d\n",
	       (int)delivered, (int)last_value);
	return 0;
}
