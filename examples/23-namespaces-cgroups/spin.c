/*
 * spin.c - burn CPU for a given wall-clock time and report the share
 * of CPU time actually received.
 *
 * Under cpu.max "20000 100000" the share is about 20%.
 *
 * Usage: spin seconds
 */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static double now(clockid_t clk)
{
	struct timespec ts;

	clock_gettime(clk, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

int main(int argc, char *argv[])
{
	double secs = argc > 1 ? atof(argv[1]) : 1.0;
	double w0 = now(CLOCK_MONOTONIC), c0 = now(CLOCK_PROCESS_CPUTIME_ID);
	double wall, cpu;

	while (now(CLOCK_MONOTONIC) - w0 < secs)
		;	/* busy loop */
	wall = now(CLOCK_MONOTONIC) - w0;
	cpu = now(CLOCK_PROCESS_CPUTIME_ID) - c0;
	printf("wall %.2f s, cpu %.2f s, share %.0f%%\n", wall, cpu,
	       100 * cpu / wall);
	return 0;
}
