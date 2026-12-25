// coalesce: standard signals are not queued, real-time signals are.
// All signals are sent while blocked, then unblocked at once.
// With "-n" the handlers do not block each other (empty sa_mask).
#define _GNU_SOURCE
#include <signal.h>
#include <stdio.h>
#include <unistd.h>

#define MAXLOG 64
static volatile sig_atomic_t nlog;
static int log_sig[MAXLOG], log_val[MAXLOG], log_code[MAXLOG];

/* The handler only stores data; printing happens later in main(). */
static void handler(int sig, siginfo_t *si, void *uc)
{
	(void)uc;
	if (nlog < MAXLOG) {
		log_sig[nlog] = sig;
		log_val[nlog] = si->si_value.sival_int;
		log_code[nlog] = si->si_code;
		nlog++;
	}
}

static const char *code_name(int code)
{
	return code == SI_USER ? "SI_USER" : code == SI_QUEUE ? "SI_QUEUE" :
	       code == SI_TKILL ? "SI_TKILL" : "other";
}

static const char *sig_name(int sig)
{
	static char buf[16];

	if (sig >= SIGRTMIN) {
		snprintf(buf, sizeof(buf), "SIGRTMIN+%d", sig - SIGRTMIN);
		return buf;
	}
	return sig == SIGUSR1 ? "SIGUSR1" : sig == SIGUSR2 ? "SIGUSR2" : "?";
}

int main(int argc, char **argv)
{
	int nomask = argc > 1 && argv[1][0] == '-' && argv[1][1] == 'n';
	struct sigaction sa = { .sa_sigaction = handler, .sa_flags = SA_SIGINFO };
	int sigs[] = { SIGUSR2, SIGUSR1, SIGRTMIN + 1, SIGRTMIN };
	sigset_t set, old;

	sigemptyset(&set);
	for (unsigned i = 0; i < sizeof(sigs) / sizeof(sigs[0]); i++) {
		sigaddset(&set, sigs[i]);
		/* Block everything we handle, so handlers do not interrupt each other. */
		if (!nomask)
			sigaddset(&sa.sa_mask, sigs[i]);
	}
	for (unsigned i = 0; i < sizeof(sigs) / sizeof(sigs[0]); i++)
		sigaction(sigs[i], &sa, NULL);

	sigprocmask(SIG_BLOCK, &set, &old);
	printf("SIGRTMIN=%d SIGRTMAX=%d\n", SIGRTMIN, SIGRTMAX);

	for (int i = 1; i <= 3; i++) {
		union sigval v = { .sival_int = i };

		kill(getpid(), SIGUSR2);
		kill(getpid(), SIGUSR1);
		sigqueue(getpid(), SIGRTMIN + 1, v);
		v.sival_int = 10 * i;
		sigqueue(getpid(), SIGRTMIN, v);
	}
	printf("sent 3 x SIGUSR2, 3 x SIGUSR1, 3 x SIGRTMIN+1, 3 x SIGRTMIN while blocked\n");

	sigprocmask(SIG_SETMASK, &old, NULL); /* everything is delivered here */

	printf("delivered %d signals, in this order:\n", (int)nlog);
	for (int i = 0; i < nlog; i++)
		printf("  %-11s si_code=%-8s value=%d\n", sig_name(log_sig[i]),
		       code_name(log_code[i]), log_val[i]);
	return 0;
}
