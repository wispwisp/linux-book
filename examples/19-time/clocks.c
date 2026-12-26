// clocks: print the value and the resolution of every POSIX clock.
// The resolution of the coarse clocks equals one tick, so it reveals HZ.
#include <stdio.h>
#include <time.h>

// ANCHOR: table
static const struct {
	clockid_t id;
	const char *name;
} clocks[] = {
	{ CLOCK_REALTIME,           "CLOCK_REALTIME" },
	{ CLOCK_REALTIME_COARSE,    "CLOCK_REALTIME_COARSE" },
	{ CLOCK_TAI,                "CLOCK_TAI" },
	{ CLOCK_MONOTONIC,          "CLOCK_MONOTONIC" },
	{ CLOCK_MONOTONIC_COARSE,   "CLOCK_MONOTONIC_COARSE" },
	{ CLOCK_MONOTONIC_RAW,      "CLOCK_MONOTONIC_RAW" },
	{ CLOCK_BOOTTIME,           "CLOCK_BOOTTIME" },
	{ CLOCK_PROCESS_CPUTIME_ID, "CLOCK_PROCESS_CPUTIME_ID" },
	{ CLOCK_THREAD_CPUTIME_ID,  "CLOCK_THREAD_CPUTIME_ID" },
};
// ANCHOR_END: table

int main(void)
{
	struct timespec ts, res, coarse;

	printf("%-26s %22s %14s\n", "clock", "value", "resolution");
	for (unsigned i = 0; i < sizeof(clocks) / sizeof(clocks[0]); i++) {
		if (clock_gettime(clocks[i].id, &ts) || clock_getres(clocks[i].id, &res)) {
			perror(clocks[i].name);
			return 1;
		}
		printf("%-26s %12lld.%09ld %11ld ns\n", clocks[i].name,
		       (long long)ts.tv_sec, ts.tv_nsec,
		       res.tv_sec * 1000000000L + res.tv_nsec);
	}

	// One tick of the coarse clocks is 1/HZ seconds.
	clock_getres(CLOCK_MONOTONIC_COARSE, &coarse);
	printf("HZ = %ld\n", 1000000000L / coarse.tv_nsec);
	return 0;
}
