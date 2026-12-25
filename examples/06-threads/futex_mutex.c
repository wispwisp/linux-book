// A mutex built directly on futex(2), after U. Drepper, "Futexes Are Tricky":
// 0 = unlocked, 1 = locked with no waiters, 2 = locked, maybe with waiters.
// Usage: futex_mutex [threads] [iterations]
#define _GNU_SOURCE
#include <linux/futex.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

typedef struct { _Atomic unsigned int word; } fmutex;

static _Atomic long n_wait, n_wake;      // how often we really entered the kernel

static void futex_wait(_Atomic unsigned int *w, unsigned int val)
{
	atomic_fetch_add_explicit(&n_wait, 1, memory_order_relaxed);
	syscall(SYS_futex, w, FUTEX_WAIT_PRIVATE, val, NULL, NULL, 0);
}

static void futex_wake(_Atomic unsigned int *w, int n)
{
	atomic_fetch_add_explicit(&n_wake, 1, memory_order_relaxed);
	syscall(SYS_futex, w, FUTEX_WAKE_PRIVATE, n, NULL, NULL, 0);
}

// ANCHOR: lock
static void fmutex_lock(fmutex *m)
{
	unsigned int c = 0;
	// Fast path: 0 -> 1, no system call at all.
	if (atomic_compare_exchange_strong(&m->word, &c, 1))
		return;
	// Slow path: announce a waiter (state 2) and sleep while it stays 2.
	if (c != 2)
		c = atomic_exchange(&m->word, 2);
	while (c != 0) {
		futex_wait(&m->word, 2);
		c = atomic_exchange(&m->word, 2);
	}
}

static void fmutex_unlock(fmutex *m)
{
	// 1 -> 0: nobody waits, done. 2 -> 0: somebody may sleep, wake one.
	if (atomic_exchange(&m->word, 0) == 2)
		futex_wake(&m->word, 1);
}
// ANCHOR_END: lock

static fmutex fm;
static pthread_mutex_t pm = PTHREAD_MUTEX_INITIALIZER;
static long counter;
static long iters;
static int use_pthread;

static void *worker(void *arg)
{
	(void)arg;
	for (long i = 0; i < iters; i++) {
		if (use_pthread) {
			pthread_mutex_lock(&pm);
			counter++;
			pthread_mutex_unlock(&pm);
		} else {
			fmutex_lock(&fm);
			counter++;
			fmutex_unlock(&fm);
		}
	}
	return NULL;
}

static double run(int nthreads)
{
	pthread_t t[64];
	struct timespec a, b;
	counter = 0;
	n_wait = n_wake = 0;
	clock_gettime(CLOCK_MONOTONIC, &a);
	for (int i = 0; i < nthreads; i++)
		pthread_create(&t[i], NULL, worker, NULL);
	for (int i = 0; i < nthreads; i++)
		pthread_join(t[i], NULL);
	clock_gettime(CLOCK_MONOTONIC, &b);
	return (b.tv_sec - a.tv_sec) * 1e3 + (b.tv_nsec - a.tv_nsec) / 1e6;
}

int main(int argc, char **argv)
{
	int nthreads = argc > 1 ? atoi(argv[1]) : 4;
	iters = argc > 2 ? atol(argv[2]) : 1000000;
	if (nthreads < 1 || nthreads > 64)
		nthreads = 4;

	run(nthreads);                          // warm-up: page faults, CPU frequency
	double ms = run(nthreads);
	printf("futex mutex:   %d threads x %ld: counter=%ld (expected %ld) %.1f ms, "
	       "futex_wait=%ld futex_wake=%ld\n", nthreads, iters, counter,
	       nthreads * iters, ms, (long)n_wait, (long)n_wake);
	use_pthread = 1;
	ms = run(nthreads);
	printf("pthread mutex: %d threads x %ld: counter=%ld (expected %ld) %.1f ms\n",
	       nthreads, iters, counter, nthreads * iters, ms);
	return counter == nthreads * iters ? 0 : 1;
}
