/*
 * A SCHED_FIFO process and a SCHED_OTHER process, both CPU-bound, share one
 * CPU. The RT class is above the fair class, so without protection the fair
 * task would never run; the fair server (a SCHED_DEADLINE reservation of the
 * fair class, 50 ms every 1 s by default) still lets it run a little.
 * Needs CAP_SYS_NICE (or RLIMIT_RTPRIO) for SCHED_FIFO.
 *
 * usage: rt_hog [-c cpu] [-t seconds] [-p rtprio]
 */
#include "sched_util.h"
#include <errno.h>
#include <signal.h>
#include <sys/wait.h>

int main(int argc, char **argv)
{
	int cpu = 0, secs = 5, prio = 10, opt;
	int ready[2];
	pid_t rt, fair;
	char c;

	while ((opt = getopt(argc, argv, "c:t:p:")) != -1) {
		switch (opt) {
		case 'c': cpu = atoi(optarg); break;
		case 't': secs = atoi(optarg); break;
		case 'p': prio = atoi(optarg); break;
		default: return 2;
		}
	}
	pin_to_cpu(cpu);	/* children inherit the affinity */

	/* Check the permission first, in the parent, and drop back. */
	struct sched_param sp = { .sched_priority = prio }, sp0 = { 0 };

	if (sched_setscheduler(0, SCHED_FIFO, &sp)) {
		printf("SCHED_FIFO: %s\n", strerror(errno));
		return 1;
	}
	sched_setscheduler(0, SCHED_OTHER, &sp0);

	if (pipe(ready))
		die("pipe");
	// ANCHOR: children
	fair = fork();
	if (fair == 0)
		for (;;)
			;
	rt = fork();
	if (rt == 0) {
		if (sched_setscheduler(0, SCHED_FIFO, &sp))
			die("child SCHED_FIFO");
		if (write(ready[1], "x", 1) != 1)
			die("write");
		for (;;)
			;
	}
	/* The parent must outrank the RT hog to be able to stop it. */
	sp.sched_priority = prio + 1;
	if (sched_setscheduler(0, SCHED_FIFO, &sp))
		die("parent SCHED_FIFO");
	if (read(ready[0], &c, 1) != 1)
		die("read");
	// ANCHOR_END: children

	long long r0[2], r1[2], w, n;
	pid_t who[2] = { rt, fair };

	for (int i = 0; i < 2; i++)
		read_schedstat(who[i], &r0[i], &w, &n);
	sleep(secs);
	for (int i = 0; i < 2; i++)
		read_schedstat(who[i], &r1[i], &w, &n);
	kill(rt, SIGKILL);
	kill(fair, SIGKILL);
	waitpid(rt, NULL, 0);
	waitpid(fair, NULL, 0);

	printf("CPU %d, %d s\n", cpu, secs);
	printf("SCHED_FIFO %-3d  %6lld ms  %5.1f%%\n", prio, (r1[0] - r0[0]) / 1000000,
	       100.0 * (r1[0] - r0[0]) / (secs * 1e9));
	printf("SCHED_OTHER     %6lld ms  %5.1f%%\n", (r1[1] - r0[1]) / 1000000,
	       100.0 * (r1[1] - r0[1]) / (secs * 1e9));
	return 0;
}
