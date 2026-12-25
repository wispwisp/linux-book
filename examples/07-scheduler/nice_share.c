/*
 * Several CPU-bound processes share one CPU. Each argument is either a nice
 * value (-20..19, raising priority needs CAP_SYS_NICE) or "idle" for
 * SCHED_IDLE. A nice value may be followed by ":usec" to request a custom
 * EEVDF slice through sched_attr.sched_runtime. The program compares the measured CPU share of every process
 * with the share predicted from the kernel weight table.
 *
 * usage: nice_share [-c cpu] [-t seconds] spec...
 */
#include "sched_util.h"
#include <signal.h>
#include <sys/wait.h>

#define MAXP 16

/* kernel/sched/core.c: sched_prio_to_weight[] */
static const int prio_to_weight[40] = {
	88761, 71755, 56483, 46273, 36291, 29154, 23254, 18705, 14949, 11916,
	9548, 7620, 6100, 4904, 3906, 3121, 2501, 1991, 1586, 1277,
	1024, 820, 655, 526, 423, 335, 272, 215, 172, 137,
	110, 87, 70, 56, 45, 36, 29, 23, 18, 15,
};
#define WEIGHT_IDLEPRIO 3

int main(int argc, char **argv)
{
	int cpu = 0, secs = 3, n = 0, opt;
	pid_t pid[MAXP];
	long long w[MAXP], run0[MAXP], run1[MAXP], cnt0[MAXP], cnt1[MAXP];
	long long wsum = 0, rsum = 0, wait;
	int ready[2];

	while ((opt = getopt(argc, argv, "c:t:")) != -1) {
		if (opt == 'c')
			cpu = atoi(optarg);
		else if (opt == 't')
			secs = atoi(optarg);
		else
			return 2;
	}
	if (optind == argc || argc - optind > MAXP) {
		fprintf(stderr, "usage: %s [-c cpu] [-t sec] nice|idle...\n", argv[0]);
		return 2;
	}
	if (pipe(ready))
		die("pipe");

	for (int i = optind; i < argc; i++, n++) {
		int idle = !strcmp(argv[i], "idle");
		int nice = idle ? 0 : atoi(argv[i]);
		char *colon = strchr(argv[i], ':');
		unsigned long long slice = colon ? atoll(colon + 1) * 1000ULL : 0;

		w[n] = idle ? WEIGHT_IDLEPRIO : prio_to_weight[nice + 20];
		wsum += w[n];
		pid[n] = fork();
		if (pid[n] < 0)
			die("fork");
		// ANCHOR: child
		if (pid[n] == 0) {
			pin_to_cpu(cpu);
			if (idle) {
				struct sched_param sp = { 0 };

				if (sched_setscheduler(0, SCHED_IDLE, &sp))
					die("SCHED_IDLE");
			} else {
				struct sched_attr a = {
					.size = sizeof(a),
					.sched_policy = SCHED_OTHER,
					.sched_nice = nice,
					.sched_runtime = slice,	/* 0: default slice */
				};

				if (sched_setattr(0, &a, 0))
					die("sched_setattr");
			}
			close(ready[0]);
			if (write(ready[1], "x", 1) != 1)
				die("write");
			for (;;)	/* CPU-bound until killed */
				;
		}
		// ANCHOR_END: child
	}
	close(ready[1]);
	for (int i = 0; i < n; i++) {
		char c;

		if (read(ready[0], &c, 1) != 1)
			die("read");
	}

	// ANCHOR: measure
	usleep(200000);		/* let the competition settle */
	for (int i = 0; i < n; i++) {
		read_schedstat(pid[i], &run0[i], &wait, &cnt0[i]);
	}
	sleep(secs);
	for (int i = 0; i < n; i++) {
		read_schedstat(pid[i], &run1[i], &wait, &cnt1[i]);
		rsum += run1[i] - run0[i];
	}
	// ANCHOR_END: measure
	for (int i = 0; i < n; i++) {
		kill(pid[i], SIGKILL);
		waitpid(pid[i], NULL, 0);
	}

	printf("CPU %d, %d s, %d processes\n", cpu, secs, n);
	printf("%-8s %6s %9s %9s %8s %8s %8s\n", "spec", "weight",
	       "expected", "measured", "cpu_ms", "runs", "avg_run");
	for (int i = 0; i < n; i++) {
		long long r = run1[i] - run0[i], c = cnt1[i] - cnt0[i];

		printf("%-8s %6lld %8.1f%% %8.1f%% %8lld %8lld %5.2f ms\n",
		       argv[optind + i], w[i], 100.0 * w[i] / wsum,
		       100.0 * r / rsum, r / 1000000, c,
		       c ? r / 1e6 / c : 0.0);
	}
	return 0;
}
