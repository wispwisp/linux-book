// sleepjitter: measure how much longer than requested nanosleep() sleeps,
// first with the default timer slack and then with a 1 ns slack set via
// prctl(PR_SET_TIMERSLACK).
//
//   sleepjitter [ITERATIONS]
#include <stdio.h>
#include <stdlib.h>
#include <sys/prctl.h>
#include <time.h>

static long long now_ns(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

static int cmp(const void *a, const void *b)
{
	long long x = *(const long long *)a, y = *(const long long *)b;

	return (x > y) - (x < y);
}

static long slack_from_proc(void)
{
	FILE *f = fopen("/proc/self/timerslack_ns", "r");
	long v = -1;

	if (f) {
		if (fscanf(f, "%ld", &v) != 1)
			v = -1;
		fclose(f);
	}
	return v;
}

// ANCHOR: measure
// Sleep `us` microseconds `n` times; print median and maximum overshoot.
static long long run(long us, int n)
{
	long long *over = malloc(n * sizeof(*over));
	struct timespec req = { us / 1000000, (us % 1000000) * 1000 };

	for (int i = 0; i < n; i++) {
		long long t0 = now_ns();

		nanosleep(&req, NULL);
		over[i] = now_ns() - t0 - us * 1000LL;
	}
	qsort(over, n, sizeof(*over), cmp);
	long long med = over[n / 2];
	printf("  sleep %6ld us: overshoot median %7.1f us, max %7.1f us\n",
	       us, med / 1e3, over[n - 1] / 1e3);
	free(over);
	return med;
}
// ANCHOR_END: measure

int main(int argc, char **argv)
{
	int n = argc > 1 ? atoi(argv[1]) : 200;
	static const long sleeps[] = { 10, 100, 1000, 10000 };
	long long def100 = 0, tight100 = 0;

	// ANCHOR: slack
	printf("timer slack %ld ns (prctl: %d)\n", slack_from_proc(),
	       prctl(PR_GET_TIMERSLACK, 0, 0, 0, 0));
	for (unsigned i = 0; i < sizeof(sleeps) / sizeof(sleeps[0]); i++) {
		long long m = run(sleeps[i], sleeps[i] >= 10000 ? n / 4 : n);
		if (sleeps[i] == 100)
			def100 = m;
	}

	prctl(PR_SET_TIMERSLACK, 1, 0, 0, 0);	// 1 ns: no batching
	printf("timer slack %ld ns\n", slack_from_proc());
	for (unsigned i = 0; i < sizeof(sleeps) / sizeof(sleeps[0]); i++) {
		long long m = run(sleeps[i], sleeps[i] >= 10000 ? n / 4 : n);
		if (sleeps[i] == 100)
			tight100 = m;
	}
	// ANCHOR_END: slack
	printf("100 us sleep: slack adds %.1f us to the median\n", (def100 - tight100) / 1e3);
	return 0;
}
