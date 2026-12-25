// clock_kinds.c - call clock_gettime() for several clocks; run it under
// strace to see which of them leave the vDSO and enter the kernel.
#include <stdio.h>
#include <time.h>

int main(void)
{
	// ANCHOR: clocks
	static const struct { clockid_t id; const char *name; } clocks[] = {
		{ CLOCK_REALTIME,           "CLOCK_REALTIME" },
		{ CLOCK_MONOTONIC,          "CLOCK_MONOTONIC" },
		{ CLOCK_MONOTONIC_COARSE,   "CLOCK_MONOTONIC_COARSE" },
		{ CLOCK_BOOTTIME,           "CLOCK_BOOTTIME" },
		{ CLOCK_PROCESS_CPUTIME_ID, "CLOCK_PROCESS_CPUTIME_ID" },
	};
	// ANCHOR_END: clocks

	for (unsigned i = 0; i < sizeof(clocks) / sizeof(clocks[0]); i++) {
		struct timespec ts;

		if (clock_gettime(clocks[i].id, &ts) != 0)
			return 1;
		printf("%-26s %12ld.%09ld\n", clocks[i].name, ts.tv_sec, ts.tv_nsec);
	}
	return 0;
}
