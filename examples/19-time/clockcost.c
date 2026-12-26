// clockcost: measure the average cost of one clock_gettime() call for
// several clocks, and of a bare rdtsc instruction for comparison.
//
//   clockcost [ITERATIONS]
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <x86intrin.h>

static long long ns_of(const struct timespec *t)
{
	return t->tv_sec * 1000000000LL + t->tv_nsec;
}

// ANCHOR: measure
static double cost(clockid_t id, long n)
{
	struct timespec a, b, t;

	clock_gettime(CLOCK_MONOTONIC, &a);
	for (long i = 0; i < n; i++)
		clock_gettime(id, &t);
	clock_gettime(CLOCK_MONOTONIC, &b);
	return (double)(ns_of(&b) - ns_of(&a)) / n;
}
// ANCHOR_END: measure

int main(int argc, char **argv)
{
	long n = argc > 1 ? atol(argv[1]) : 200000;
	static const struct {
		clockid_t id;
		const char *name;
	} c[] = {
		{ CLOCK_MONOTONIC_COARSE,   "CLOCK_MONOTONIC_COARSE" },
		{ CLOCK_REALTIME_COARSE,    "CLOCK_REALTIME_COARSE" },
		{ CLOCK_MONOTONIC,          "CLOCK_MONOTONIC" },
		{ CLOCK_REALTIME,           "CLOCK_REALTIME" },
		{ CLOCK_MONOTONIC_RAW,      "CLOCK_MONOTONIC_RAW" },
		{ CLOCK_BOOTTIME,           "CLOCK_BOOTTIME" },
		{ CLOCK_PROCESS_CPUTIME_ID, "CLOCK_PROCESS_CPUTIME_ID" },
	};
	struct timespec a, b;
	unsigned long long sink = 0;

	for (unsigned i = 0; i < sizeof(c) / sizeof(c[0]); i++)
		printf("%-26s %8.1f ns/call\n", c[i].name, cost(c[i].id, n));

	clock_gettime(CLOCK_MONOTONIC, &a);
	for (long i = 0; i < n; i++)
		sink += __rdtsc();
	clock_gettime(CLOCK_MONOTONIC, &b);
	printf("%-26s %8.1f ns/call\n", "rdtsc", (double)(ns_of(&b) - ns_of(&a)) / n);
	return sink == 1;	// keep the loop from being optimized away
}
