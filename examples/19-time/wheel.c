// wheel: place timers into a model of the kernel timer wheel and show
// the level, the granularity and the real expiry of each one. The index
// calculation is the same as calc_wheel_index() in kernel/time/timer.c
// for HZ=1000 (9 levels of 64 buckets, each level 8 times coarser).
//
//   wheel [CLK] [TIMEOUT_MS]...
#include <stdio.h>
#include <stdlib.h>

#define LVL_CLK_SHIFT	3
#define LVL_SHIFT(n)	((n) * LVL_CLK_SHIFT)
#define LVL_GRAN(n)	(1UL << LVL_SHIFT(n))
#define LVL_BITS	6
#define LVL_SIZE	(1UL << LVL_BITS)
#define LVL_MASK	(LVL_SIZE - 1)
#define LVL_OFFS(n)	((n) * LVL_SIZE)
#define LVL_START(n)	((LVL_SIZE - 1) << (((n) - 1) * LVL_CLK_SHIFT))
#define LVL_DEPTH	9
#define WHEEL_TIMEOUT_CUTOFF	(LVL_START(LVL_DEPTH))
#define WHEEL_TIMEOUT_MAX	(WHEEL_TIMEOUT_CUTOFF - LVL_GRAN(LVL_DEPTH - 1))

// ANCHOR: index
static unsigned calc_index(unsigned long expires, unsigned lvl,
			   unsigned long *bucket_expiry)
{
	// Round up to the level granularity: a timer must never fire early.
	expires = (expires >> LVL_SHIFT(lvl)) + 1;
	*bucket_expiry = expires << LVL_SHIFT(lvl);
	return LVL_OFFS(lvl) + (expires & LVL_MASK);
}

static unsigned calc_wheel_index(unsigned long expires, unsigned long clk,
				 unsigned long *bucket_expiry, unsigned *level)
{
	unsigned long delta = expires - clk;
	unsigned lvl;

	if ((long)delta < 0) {	// already expired: next bucket of level 0
		*bucket_expiry = clk;
		*level = 0;
		return clk & LVL_MASK;
	}
	for (lvl = 0; lvl < LVL_DEPTH - 1; lvl++)
		if (delta < LVL_START(lvl + 1))
			break;
	if (lvl == LVL_DEPTH - 1 && delta >= WHEEL_TIMEOUT_CUTOFF)
		expires = clk + WHEEL_TIMEOUT_MAX;	// cap huge timeouts
	*level = lvl;
	return calc_index(expires, lvl, bucket_expiry);
}
// ANCHOR_END: index

int main(int argc, char **argv)
{
	// An arbitrary "current jiffies" value, like the kernel's base->clk.
	unsigned long clk = argc > 1 ? strtoul(argv[1], NULL, 0) : 1000003;
	static const unsigned long def[] = { 1, 10, 63, 64, 100, 200, 1000, 5000,
					     30000, 300000, 3600000, 86400000 };
	int n = argc > 2 ? argc - 2 : (int)(sizeof(def) / sizeof(def[0]));

	printf("clk = %lu\n", clk);
	printf("%12s %5s %6s %12s %12s %10s\n", "timeout,ms", "level", "bucket",
	       "granularity", "fires after", "late by");
	for (int i = 0; i < n; i++) {
		unsigned long t = argc > 2 ? strtoul(argv[i + 2], NULL, 0) : def[i];
		unsigned long bexp;
		unsigned lvl, idx = calc_wheel_index(clk + t, clk, &bexp, &lvl);

		printf("%12lu %5u %6u %10lu ms %9lu ms %7lu ms\n", t, lvl, idx,
		       LVL_GRAN(lvl), bexp - clk, bexp - clk - t);
	}
	return 0;
}
