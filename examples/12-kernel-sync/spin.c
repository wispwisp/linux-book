// spin.c - three spinlock algorithms in user space: test-and-set,
// test-and-test-and-set and ticket. Every thread takes the lock in a loop
// for a fixed time; we count acquisitions per thread.
// Usage: spin tas|ttas|ticket [THREADS] [MILLISECONDS]
#define _GNU_SOURCE
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

// ANCHOR: locks
/* test-and-set: every attempt is an atomic exchange on the lock word */
static void tas_lock(int *l)
{
	while (__atomic_exchange_n(l, 1, __ATOMIC_ACQUIRE))
		__builtin_ia32_pause();
}

/* test-and-test-and-set: spin on a plain load, exchange only when free */
static void ttas_lock(int *l)
{
	for (;;) {
		if (!__atomic_exchange_n(l, 1, __ATOMIC_ACQUIRE))
			return;
		while (__atomic_load_n(l, __ATOMIC_RELAXED))
			__builtin_ia32_pause();
	}
}

static void flag_unlock(int *l)
{
	__atomic_store_n(l, 0, __ATOMIC_RELEASE);
}

/* ticket lock: take a number, wait until it is served */
struct ticket {
	unsigned short owner;   /* ticket being served */
	unsigned short next;    /* next ticket to hand out */
};

static void ticket_lock(struct ticket *t)
{
	unsigned short me = __atomic_fetch_add(&t->next, 1, __ATOMIC_RELAXED);

	while (__atomic_load_n(&t->owner, __ATOMIC_ACQUIRE) != me)
		__builtin_ia32_pause();
}

static void ticket_unlock(struct ticket *t)
{
	__atomic_store_n(&t->owner, t->owner + 1, __ATOMIC_RELEASE);
}
// ANCHOR_END: locks

static int flag;
static struct ticket ticket;
static long shared_data;
static volatile int stop;
static const char *mode;

struct stat {
	_Alignas(64) long count;
};
static struct stat stats[64];

static void *worker(void *arg)
{
	struct stat *st = arg;
	int m = strcmp(mode, "tas") == 0 ? 0 : strcmp(mode, "ttas") == 0 ? 1 : 2;

	while (!stop) {
		if (m == 0)
			tas_lock(&flag);
		else if (m == 1)
			ttas_lock(&flag);
		else
			ticket_lock(&ticket);
		/* a short critical section */
		for (int i = 0; i < 50; i++)
			shared_data++;
		if (m == 2)
			ticket_unlock(&ticket);
		else
			flag_unlock(&flag);
		st->count++;
	}
	return NULL;
}

int main(int argc, char **argv)
{
	if (argc < 2) {
		fprintf(stderr, "usage: %s tas|ttas|ticket [threads] [ms]\n", argv[0]);
		return 2;
	}
	mode = argv[1];
	int n = argc > 2 ? atoi(argv[2]) : 4;
	int ms = argc > 3 ? atoi(argv[3]) : 1000;
	if (n < 1 || n > 64)
		return 2;

	pthread_t th[64];
	for (int i = 0; i < n; i++) {
		pthread_create(&th[i], NULL, worker, &stats[i]);
		/* pin thread i to CPU i so that the threads really run in parallel */
		cpu_set_t set;
		CPU_ZERO(&set);
		CPU_SET(i % sysconf(_SC_NPROCESSORS_ONLN), &set);
		pthread_setaffinity_np(th[i], sizeof(set), &set);
	}
	usleep(ms * 1000);
	stop = 1;
	long total = 0, min = -1, max = 0;
	for (int i = 0; i < n; i++) {
		pthread_join(th[i], NULL);
		long c = stats[i].count;
		total += c;
		if (min < 0 || c < min)
			min = c;
		if (c > max)
			max = c;
	}
	printf("%-6s threads=%d acquisitions=%ld per_sec=%.2fM min/max=%.2f\n",
	       mode, n, total, total / (ms / 1000.0) / 1e6, (double)min / max);
	return 0;
}
