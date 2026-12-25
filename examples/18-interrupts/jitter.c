// jitter: spin on one CPU reading the clock and record every gap longer
// than a threshold. Such gaps are time the CPU spent elsewhere: in
// interrupt handlers, softirqs, or other tasks.
//
// The loop reads the TSC directly (rdtsc): it costs a few nanoseconds,
// while clock_gettime() may be a real system call when the clocksource
// is not the TSC. The TSC rate is calibrated against CLOCK_MONOTONIC.
//
//   jitter CPU SECONDS [THRESHOLD_NS]
#define _GNU_SOURCE
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <x86intrin.h>

static inline unsigned long long now_ns(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000000000ULL + ts.tv_nsec;
}

int main(int argc, char **argv)
{
	int cpu = argc > 1 ? atoi(argv[1]) : 0;
	double secs = argc > 2 ? atof(argv[2]) : 1.0;
	unsigned long long thr = argc > 3 ? atoll(argv[3]) : 1000;
	// Histogram buckets in microseconds: [1,2) [2,5) [5,10) [10,50) [50,100) [100,inf)
	static const unsigned long long edge[] = { 1000, 2000, 5000, 10000, 50000, 100000 };
	static const char *label[] = { "1-2 us", "2-5 us", "5-10 us", "10-50 us",
				       "50-100 us", ">=100 us" };
	unsigned long hist[6] = { 0 };
	unsigned long long start, prev, end, stolen = 0, maxgap = 0;
	unsigned long gaps = 0;
	cpu_set_t set;

	CPU_ZERO(&set);
	CPU_SET(cpu, &set);
	if (sched_setaffinity(0, sizeof(set), &set)) {
		perror("sched_setaffinity");
		return 1;
	}

	// Calibrate: TSC ticks per nanosecond over 100 ms.
	unsigned long long c0 = __rdtsc(), n0 = now_ns(), n1;

	while ((n1 = now_ns()) - n0 < 100000000ULL)
		;
	double tpn = (double)(__rdtsc() - c0) / (n1 - n0);

	// ANCHOR: loop
	start = prev = __rdtsc();
	end = start + (unsigned long long)(secs * 1e9 * tpn);
	for (;;) {
		unsigned long long t = __rdtsc(), d = (t - prev) / tpn;

		if (d >= thr) {
			gaps++;
			stolen += d;
			if (d > maxgap)
				maxgap = d;
			for (int i = 5; i >= 0; i--)
				if (d >= edge[i]) {
					hist[i]++;
					break;
				}
		}
		prev = t;
		if (t >= end)
			break;
	}
	// ANCHOR_END: loop

	double run = (prev - start) / tpn / 1e9;

	printf("CPU %d, %.2f s, threshold %llu ns\n", cpu, run, thr);
	printf("gaps: %lu (%.0f per second), stolen %.3f ms (%.3f%%), max %.1f us\n",
	       gaps, gaps / run, stolen / 1e6, stolen / (run * 1e7), maxgap / 1e3);
	for (int i = 0; i < 6; i++)
		printf("  %-9s %8lu\n", label[i], hist[i]);
	return 0;
}
