// tickgap: spin on one CPU and record every moment the loop was
// interrupted for longer than a threshold. On a busy CPU the periodic
// tick is the most regular source of such gaps, so the distance between
// consecutive gaps reveals the tick period, 1/HZ.
//
//   tickgap CPU [SECONDS] [THRESHOLD_NS]
#define _GNU_SOURCE
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <x86intrin.h>

#define MAXGAPS 100000

static unsigned long long mono_ns(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000000000ULL + ts.tv_nsec;
}

static int cmp(const void *a, const void *b)
{
	double x = *(const double *)a, y = *(const double *)b;

	return (x > y) - (x < y);
}

int main(int argc, char **argv)
{
	int cpu = argc > 1 ? atoi(argv[1]) : 0;
	double secs = argc > 2 ? atof(argv[2]) : 1.0;
	double thr = argc > 3 ? atof(argv[3]) : 700;
	static double at[MAXGAPS], dist[MAXGAPS];
	unsigned long n = 0, near_tick = 0;
	double stolen = 0;
	cpu_set_t set;

	CPU_ZERO(&set);
	CPU_SET(cpu, &set);
	if (sched_setaffinity(0, sizeof(set), &set)) {
		perror("sched_setaffinity");
		return 1;
	}

	// Calibrate the TSC against CLOCK_MONOTONIC over 100 ms.
	unsigned long long c0 = __rdtsc(), n0 = mono_ns();
	while (mono_ns() - n0 < 100000000ULL)
		;
	double per_ns = (double)(__rdtsc() - c0) / (mono_ns() - n0);

	// ANCHOR: spin
	unsigned long long start = __rdtsc(), prev = start;
	unsigned long long end = start + (unsigned long long)(secs * 1e9 * per_ns);

	while (prev < end && n < MAXGAPS) {
		unsigned long long now = __rdtsc();

		double gap = (now - prev) / per_ns;

		if (gap > thr) {	// the loop was interrupted
			at[n++] = (now - start) / per_ns;
			stolen += gap;
		}
		prev = now;
	}
	// ANCHOR_END: spin

	for (unsigned long i = 1; i < n; i++) {
		dist[i - 1] = at[i] - at[i - 1];
		if (dist[i - 1] > 900e3 && dist[i - 1] < 1100e3)
			near_tick++;
	}
	if (n < 2) {
		printf("gaps: %lu\n", n);
		return 0;
	}
	qsort(dist, n - 1, sizeof(dist[0]), cmp);
	printf("cpu %d, %.1f s, gaps longer than %.0f ns: %lu (%.0f per second)\n",
	       cpu, secs, thr, n, n / secs);
	printf("average gap %.2f us, %.2f%% of the time\n", stolen / n / 1e3,
	       stolen / (secs * 1e9) * 100);
	printf("distance between gaps: median %.1f us, 10%% %.1f us, 90%% %.1f us\n",
	       dist[(n - 1) / 2] / 1e3, dist[(n - 1) / 10] / 1e3, dist[(n - 1) * 9 / 10] / 1e3);
	printf("distances within 1 ms +-10%%: %lu of %lu\n", near_tick, n - 1);
	return 0;
}
