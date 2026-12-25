/*
 * A CPU-bound SCHED_DEADLINE task: runtime 10 ms every 100 ms (relative
 * deadline 30 ms). However hard it spins, the CBS throttles it after its
 * runtime is used up in each period, so it gets about 10% of one CPU.
 * Needs CAP_SYS_NICE; the affinity must cover the whole root domain.
 *
 * usage: dl_task [-t seconds] [-r runtime_us] [-d deadline_us] [-P period_us]
 */
#include "sched_util.h"
#include <errno.h>
#include <signal.h>
#include <sys/wait.h>

int main(int argc, char **argv)
{
	unsigned long long runtime = 10000, deadline = 30000, period = 100000;
	int secs = 3, opt;

	while ((opt = getopt(argc, argv, "t:r:d:P:")) != -1) {
		switch (opt) {
		case 't': secs = atoi(optarg); break;
		case 'r': runtime = atoll(optarg); break;
		case 'd': deadline = atoll(optarg); break;
		case 'P': period = atoll(optarg); break;
		default: return 2;
		}
	}

	// ANCHOR: setattr
	struct sched_attr a = {
		.size = sizeof(a),
		.sched_policy = SCHED_DEADLINE,
		.sched_runtime = runtime * 1000,
		.sched_deadline = deadline * 1000,
		.sched_period = period * 1000,
	};
	int ready[2];
	char c;

	if (pipe(ready))
		die("pipe");
	pid_t pid = fork();

	if (pid < 0)
		die("fork");
	if (pid == 0) {
		char err = 0;

		if (sched_setattr(0, &a, 0))
			err = errno;
		if (write(ready[1], &err, 1) != 1)
			_exit(1);
		if (err)
			_exit(1);
		for (;;)	/* CPU-bound */
			;
	}
	// ANCHOR_END: setattr
	if (read(ready[0], &c, 1) != 1)
		die("read");
	if (c) {
		printf("SCHED_DEADLINE: %s\n", strerror(c));
		waitpid(pid, NULL, 0);
		return 1;
	}

	long long r0, r1, w, n0, n1;

	read_schedstat(pid, &r0, &w, &n0);
	sleep(secs);
	read_schedstat(pid, &r1, &w, &n1);
	kill(pid, SIGKILL);
	waitpid(pid, NULL, 0);

	printf("runtime %llu us, deadline %llu us, period %llu us\n",
	       runtime, deadline, period);
	printf("CPU time in %d s: %lld ms (%.1f%% of one CPU), runs: %lld\n",
	       secs, (r1 - r0) / 1000000, 100.0 * (r1 - r0) / (secs * 1e9), n1 - n0);
	return 0;
}
