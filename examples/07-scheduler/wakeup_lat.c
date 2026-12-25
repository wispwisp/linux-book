/*
 * Wakeup latency of a periodic task. The main task sleeps until an absolute
 * time every period and measures how late it actually runs. Optionally a
 * CPU-bound "hog" process competes for the same CPU.
 *
 * usage: wakeup_lat [-c cpu] [-n loops] [-p period_us] [-N nice] [-s slice_us] [-H]
 *   -N   nice value of the sleeper (the hog stays at nice 0)
 *   -s   custom EEVDF slice for the sleeper (sched_attr.sched_runtime)
 *   -H   no hog: measure on an otherwise idle CPU
 */
#include "sched_util.h"
#include <signal.h>
#include <sys/wait.h>

static int cmp_ll(const void *a, const void *b)
{
	long long x = *(const long long *)a, y = *(const long long *)b;

	return (x > y) - (x < y);
}

int main(int argc, char **argv)
{
	int cpu = 0, loops = 2000, period_us = 1000, slice_us = 0, nice = 0;
	int hog = 1, opt;
	pid_t hog_pid = 0;

	while ((opt = getopt(argc, argv, "c:n:p:N:s:H")) != -1) {
		switch (opt) {
		case 'c': cpu = atoi(optarg); break;
		case 'n': loops = atoi(optarg); break;
		case 'p': period_us = atoi(optarg); break;
		case 'N': nice = atoi(optarg); break;
		case 's': slice_us = atoi(optarg); break;
		case 'H': hog = 0; break;
		default: return 2;
		}
	}
	long long *lat = calloc(loops, sizeof(*lat));

	if (!lat)
		die("calloc");
	pin_to_cpu(cpu);
	if (hog) {
		hog_pid = fork();
		if (hog_pid < 0)
			die("fork");
		if (hog_pid == 0)
			for (;;)	/* the hog: never sleeps */
				;
	}
	struct sched_attr a = {
		.size = sizeof(a),
		.sched_policy = SCHED_OTHER,
		.sched_nice = nice,
		.sched_runtime = slice_us * 1000ULL,	/* 0: default slice */
	};

	if (sched_setattr(0, &a, 0))
		die("sched_setattr");

	struct timespec next;

	clock_gettime(CLOCK_MONOTONIC, &next);
	for (int i = 0; i < loops; i++) {
		next.tv_nsec += period_us * 1000L;
		while (next.tv_nsec >= 1000000000L) {
			next.tv_nsec -= 1000000000L;
			next.tv_sec++;
		}
		clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, NULL);
		lat[i] = now_ns() - (next.tv_sec * 1000000000LL + next.tv_nsec);
	}
	if (hog) {
		kill(hog_pid, SIGKILL);
		waitpid(hog_pid, NULL, 0);
	}

	qsort(lat, loops, sizeof(*lat), cmp_ll);
	long long sum = 0;

	for (int i = 0; i < loops; i++)
		sum += lat[i];
	if (sched_getattr(0, &a, sizeof(a), 0))
		die("sched_getattr");
	printf("%s, sleeper nice %d slice %llu us: median %lld us, avg %lld us, "
	       "p99 %lld us, max %lld us\n",
	       hog ? "with hog" : "idle CPU", nice,
	       (unsigned long long)a.sched_runtime / 1000,
	       lat[loops / 2] / 1000, sum / loops / 1000,
	       lat[loops * 99 / 100] / 1000, lat[loops - 1] / 1000);
	return 0;
}
