// atomcost.c - what an increment costs: plain, atomic, contended, false sharing.
// Usage: atomcost [THREADS]
#define _GNU_SOURCE
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#define ITERS 20000000L

struct padded {
	_Alignas(64) long v;
};

static long shared;                 /* one cache line for everybody */
static long packed[64];             /* neighbours share a cache line */
static struct padded padded[64];    /* one cache line per thread */
static int nthreads;
static pthread_barrier_t barrier;

enum mode { PLAIN_LOCAL, ATOMIC_LOCAL, ATOMIC_SHARED, CAS_SHARED, PLAIN_PACKED, PLAIN_PADDED };

struct arg {
	enum mode mode;
	int id;
	double ns;      /* CPU time this thread spent in the loop */
};

static void *worker(void *p)
{
	struct arg *a = p;
	volatile long local = 0;
	long *mine_packed = &packed[a->id];
	long *mine_padded = &padded[a->id].v;

	struct timespec t0, t1;

	pthread_barrier_wait(&barrier);
	/* thread CPU time: waiting for a CPU on a busy machine is not counted */
	clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t0);
	switch (a->mode) {
	case PLAIN_LOCAL:
		for (long i = 0; i < ITERS; i++)
			local++;
		break;
	case ATOMIC_LOCAL:
		for (long i = 0; i < ITERS; i++)
			__atomic_fetch_add(mine_padded, 1, __ATOMIC_RELAXED);
		break;
	case ATOMIC_SHARED:
		for (long i = 0; i < ITERS; i++)
			__atomic_fetch_add(&shared, 1, __ATOMIC_RELAXED);
		break;
	case CAS_SHARED:
		for (long i = 0; i < ITERS; i++) {
			long old = __atomic_load_n(&shared, __ATOMIC_RELAXED);
			while (!__atomic_compare_exchange_n(&shared, &old, old + 1, 0,
							    __ATOMIC_RELAXED, __ATOMIC_RELAXED))
				;
		}
		break;
	case PLAIN_PACKED:
		for (long i = 0; i < ITERS; i++)
			(*(volatile long *)mine_packed)++;
		break;
	case PLAIN_PADDED:
		for (long i = 0; i < ITERS; i++)
			(*(volatile long *)mine_padded)++;
		break;
	}
	clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t1);
	a->ns = (t1.tv_sec - t0.tv_sec) * 1e9 + (t1.tv_nsec - t0.tv_nsec);
	return NULL;
}

static double run(enum mode mode, int n)
{
	pthread_t th[64];
	struct arg args[64];
	double sum = 0;

	pthread_barrier_init(&barrier, NULL, n + 1);
	for (int i = 0; i < n; i++) {
		args[i] = (struct arg){ mode, i, 0 };
		pthread_create(&th[i], NULL, worker, &args[i]);
	}
	pthread_barrier_wait(&barrier);
	for (int i = 0; i < n; i++) {
		pthread_join(th[i], NULL);
		sum += args[i].ns;
	}
	pthread_barrier_destroy(&barrier);
	return sum / n / ITERS;         /* average CPU time per increment */
}

int main(int argc, char **argv)
{
	nthreads = argc > 1 ? atoi(argv[1]) : 4;
	if (nthreads < 1 || nthreads > 64)
		return 2;

	static const struct {
		enum mode mode;
		const char *name;
	} tests[] = {
		{ PLAIN_LOCAL,   "plain ++, private variable" },
		{ ATOMIC_LOCAL,  "lock add, private cache line" },
		{ ATOMIC_SHARED, "lock add, one shared variable" },
		{ CAS_SHARED,    "cmpxchg loop, one shared variable" },
		{ PLAIN_PACKED,  "plain ++, neighbours in one line" },
		{ PLAIN_PADDED,  "plain ++, one line per thread" },
	};

	printf("%-36s %10s %10s\n", "operation", "1 thread", "threads");
	for (unsigned i = 0; i < sizeof(tests) / sizeof(tests[0]); i++) {
		double one = run(tests[i].mode, 1);
		double many = run(tests[i].mode, nthreads);
		printf("%-36s %8.2f ns %7.2f ns\n", tests[i].name, one, many);
	}
	printf("(CPU time per increment, %d threads in the right column)\n", nthreads);
	return 0;
}
