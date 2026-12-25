/*
 * CPU affinity: print the allowed CPU mask, then move the task from CPU to
 * CPU with sched_setaffinity(2) and watch sched_getcpu() and the
 * se.nr_migrations counter from /proc/self/sched.
 */
#include "sched_util.h"

static long long nr_migrations(void)
{
	char line[256];
	long long v = -1;
	FILE *f = fopen("/proc/self/sched", "r");

	if (!f)
		return -1;
	while (fgets(line, sizeof(line), f))
		if (!strncmp(line, "se.nr_migrations", 16))
			v = atoll(strchr(line, ':') + 1);
	fclose(f);
	return v;
}

int main(void)
{
	cpu_set_t set;
	int ncpu = 0;

	setvbuf(stdout, NULL, _IOLBF, 0);	/* keep order with perror() */
	if (sched_getaffinity(0, sizeof(set), &set))
		die("sched_getaffinity");
	printf("allowed CPUs:");
	for (int c = 0; c < CPU_SETSIZE; c++)
		if (CPU_ISSET(c, &set)) {
			printf(" %d", c);
			ncpu = c + 1;
		}
	printf("\nnow on CPU %d, nr_migrations=%lld\n", sched_getcpu(), nr_migrations());

	// ANCHOR: moves
	for (int c = ncpu - 1; c >= 0; c -= 2) {
		pin_to_cpu(c);	/* returns only after we run on that CPU */
		printf("pinned to %d: running on CPU %d, nr_migrations=%lld\n",
		       c, sched_getcpu(), nr_migrations());
	}

	/* An empty mask and a mask of offline CPUs are rejected. */
	CPU_ZERO(&set);
	if (sched_setaffinity(0, sizeof(set), &set))
		perror("empty mask");
	CPU_ZERO(&set);
	CPU_SET(ncpu + 100, &set);
	if (sched_setaffinity(0, sizeof(set), &set))
		perror("mask without online CPUs");
	// ANCHOR_END: moves
	return 0;
}
