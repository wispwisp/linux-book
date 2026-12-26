// posixtimer: a periodic POSIX timer delivering a real-time signal, read
// synchronously with sigwaitinfo(). The program sometimes stalls on
// purpose to show how missed periods are reported as overruns. Then a
// CPU-time timer shows that such timers are checked only on the tick.
#define _GNU_SOURCE
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static double now(clockid_t id)
{
	struct timespec ts;

	clock_gettime(id, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

static void show_proc_timers(void)
{
	char line[256];
	FILE *f = fopen("/proc/self/timers", "r");

	while (f && fgets(line, sizeof(line), f))
		printf("    %s", line);
	if (f)
		fclose(f);
}

int main(void)
{
	sigset_t set;
	siginfo_t si;
	timer_t tid;

	// Block the signal: it stays pending until sigwaitinfo() takes it.
	sigemptyset(&set);
	sigaddset(&set, SIGRTMIN);
	sigprocmask(SIG_BLOCK, &set, NULL);

	// ANCHOR: create
	struct sigevent sev = {
		.sigev_notify = SIGEV_SIGNAL,
		.sigev_signo = SIGRTMIN,
		.sigev_value.sival_int = 42,
	};
	struct itimerspec its = {
		.it_value = { 0, 1000000 },	// first expiry in 1 ms
		.it_interval = { 0, 1000000 },	// then every 1 ms
	};

	if (timer_create(CLOCK_MONOTONIC, &sev, &tid) || timer_settime(tid, 0, &its, NULL)) {
		perror("timer");
		return 1;
	}
	// ANCHOR_END: create
	printf("/proc/self/timers:\n");
	show_proc_timers();

	// ANCHOR: loop
	long total = 0;
	for (int i = 1; i <= 8; i++) {
		if (i == 4 || i == 7)
			usleep(10000);	// stall for 10 ms: about 10 periods are missed
		sigwaitinfo(&set, &si);
		total += 1 + si.si_overrun;
		printf("signal %d: si_value %d, si_overrun %d, total periods %ld\n",
		       i, si.si_value.sival_int, si.si_overrun, total);
	}
	// ANCHOR_END: loop
	timer_delete(tid);

	// ANCHOR: cputimer
	// A one-shot timer on the process CPU clock: fire after 2.5 ms of CPU time.
	struct itimerspec cpu = { .it_value = { 0, 2500000 } };
	if (timer_create(CLOCK_PROCESS_CPUTIME_ID, &sev, &tid) || timer_settime(tid, 0, &cpu, NULL)) {
		perror("cpu timer");
		return 1;
	}
	double c0 = now(CLOCK_PROCESS_CPUTIME_ID);
	struct timespec zero = { 0, 0 };
	while (sigtimedwait(&set, &si, &zero) < 0)
		;	// burn CPU until the signal is pending
	printf("CPU timer for 2.500 ms fired after %.3f ms of CPU time\n",
	       (now(CLOCK_PROCESS_CPUTIME_ID) - c0) * 1e3);
	// ANCHOR_END: cputimer
	timer_delete(tid);
	return 0;
}
