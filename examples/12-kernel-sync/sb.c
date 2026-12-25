// sb.c - the "store buffering" litmus test on real hardware.
//   CPU A: x = 1; r0 = y;        CPU B: y = 1; r1 = x;
// Can both loads return 0? Each round uses fresh variables x[i], y[i];
// the two CPUs go through the rounds in lockstep.
// Usage: sb none|mfence|lockadd [ROUNDS]
#define _GNU_SOURCE
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int *x, *y, *r0, *r1;
static long rounds;
static int mode;        /* 0: none, 1: mfence, 2: lock addl (smp_mb() on x86-64) */

static inline void fence(void)
{
	if (mode == 1)
		asm volatile("mfence" ::: "memory");
	else if (mode == 2)
		asm volatile("lock addl $0,-4(%%rsp)" ::: "memory", "cc");
	else
		asm volatile("" ::: "memory");  /* compiler barrier only */
}
static pthread_barrier_t start;
/* progress counters: a CPU starts round i only when the other one is there too */
static _Alignas(64) volatile long pos_a;
static _Alignas(64) volatile long pos_b;

// ANCHOR: body
static void *cpu_a(void *arg)
{
	(void)arg;
	pthread_barrier_wait(&start);
	for (long i = 0; i < rounds; i++) {
		while (pos_b < i)
			;
		*(volatile int *)&x[i] = 1;
		fence();
		r0[i] = *(volatile int *)&y[i];
		pos_a = i + 1;
	}
	return NULL;
}
// ANCHOR_END: body

static void *cpu_b(void *arg)
{
	(void)arg;
	pthread_barrier_wait(&start);
	for (long i = 0; i < rounds; i++) {
		while (pos_a < i)
			;
		*(volatile int *)&y[i] = 1;
		fence();
		r1[i] = *(volatile int *)&x[i];
		pos_b = i + 1;
	}
	return NULL;
}

static void pin(pthread_t t, int cpu)
{
	cpu_set_t set;
	CPU_ZERO(&set);
	CPU_SET(cpu, &set);
	pthread_setaffinity_np(t, sizeof(set), &set);
}

int main(int argc, char **argv)
{
	if (argc < 2) {
		fprintf(stderr, "usage: %s none|mfence|lockadd [rounds]\n", argv[0]);
		return 2;
	}
	mode = strcmp(argv[1], "mfence") == 0 ? 1 : strcmp(argv[1], "lockadd") == 0 ? 2 : 0;
	rounds = argc > 2 ? atol(argv[2]) : 10000000;
	x = calloc(rounds, sizeof(int));
	y = calloc(rounds, sizeof(int));
	r0 = calloc(rounds, sizeof(int));
	r1 = calloc(rounds, sizeof(int));
	if (!x || !y || !r0 || !r1)
		return 1;

	pthread_t ta, tb;
	pthread_barrier_init(&start, NULL, 2);
	pthread_create(&ta, NULL, cpu_a, NULL);
	pthread_create(&tb, NULL, cpu_b, NULL);
	pin(ta, 1);
	pin(tb, 2);
	pthread_join(ta, NULL);
	pthread_join(tb, NULL);

	long count[2][2] = { { 0, 0 }, { 0, 0 } };
	for (long i = 0; i < rounds; i++)
		count[r0[i]][r1[i]]++;
	printf("%-6s rounds=%ld  r0=0,r1=0: %ld  r0=0,r1=1: %ld  r0=1,r1=0: %ld  r0=1,r1=1: %ld\n",
	       argv[1], rounds, count[0][0], count[0][1], count[1][0], count[1][1]);
	return 0;
}
