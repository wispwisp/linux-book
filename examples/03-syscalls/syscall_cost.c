// syscall_cost.c - compare the cost of a function call, a system call
// and vDSO clock reads.
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#define N 1000000L

static double now_ns(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC_RAW, &ts);
	return ts.tv_sec * 1e9 + ts.tv_nsec;
}

// noinline + asm barrier: the compiler must really call it N times
static __attribute__((noinline)) long plain_function(long x)
{
	__asm__ volatile ("" : "+r" (x));
	return x;
}

// ANCHOR: bench
#define BENCH(label, expr)                                              \
	do {                                                            \
		double t0 = now_ns();                                   \
		for (long i = 0; i < N; i++)                            \
			expr;                                           \
		printf("%-34s %8.1f ns\n", label, (now_ns() - t0) / N); \
	} while (0)

int main(void)
{
	struct timespec ts;

	BENCH("function call", plain_function(i));
	BENCH("syscall(SYS_getppid)", syscall(SYS_getppid));
	BENCH("clock_gettime(MONOTONIC)", clock_gettime(CLOCK_MONOTONIC, &ts));
	BENCH("clock_gettime(MONOTONIC_COARSE)", clock_gettime(CLOCK_MONOTONIC_COARSE, &ts));
	BENCH("syscall(SYS_clock_gettime)", syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &ts));
	return 0;
}
// ANCHOR_END: bench
