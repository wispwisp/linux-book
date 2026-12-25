// A condition variable on a futex sequence counter, used for a bounded queue:
// one producer, several consumers. Usage: futex_cond [consumers] [items]
#define _GNU_SOURCE
#include <limits.h>
#include <linux/futex.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/syscall.h>
#include <unistd.h>

static _Atomic long n_sleeps;            // FUTEX_WAIT calls that really slept

// ANCHOR: cond
typedef struct { _Atomic unsigned int seq; } fcond;

static void fcond_wait(fcond *c, pthread_mutex_t *m)
{
	unsigned int seq = atomic_load(&c->seq);   // read BEFORE releasing the mutex
	pthread_mutex_unlock(m);
	// Sleeps only if nobody signalled since we read seq; otherwise EAGAIN at once.
	if (syscall(SYS_futex, &c->seq, FUTEX_WAIT_PRIVATE, seq, NULL, NULL, 0) == 0)
		atomic_fetch_add(&n_sleeps, 1);
	pthread_mutex_lock(m);
}

static void fcond_signal(fcond *c)
{
	atomic_fetch_add(&c->seq, 1);
	syscall(SYS_futex, &c->seq, FUTEX_WAKE_PRIVATE, 1, NULL, NULL, 0);
}

static void fcond_broadcast(fcond *c)
{
	atomic_fetch_add(&c->seq, 1);
	syscall(SYS_futex, &c->seq, FUTEX_WAKE_PRIVATE, INT_MAX, NULL, NULL, 0);
}
// ANCHOR_END: cond

#define QSIZE 16
static pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
static fcond not_empty, not_full;
static long queue[QSIZE];
static int head, count, done;
static long consumed_sum, consumed_n;

static void *consumer(void *arg)
{
	(void)arg;
	pthread_mutex_lock(&m);
	for (;;) {
		while (count == 0 && !done)          // always re-check: wakeups may be spurious
			fcond_wait(&not_empty, &m);
		if (count == 0 && done)
			break;
		long v = queue[head];
		head = (head + 1) % QSIZE;
		count--;
		consumed_sum += v;
		consumed_n++;
		fcond_signal(&not_full);
	}
	pthread_mutex_unlock(&m);
	return NULL;
}

int main(int argc, char **argv)
{
	int nc = argc > 1 ? atoi(argv[1]) : 3;
	long items = argc > 2 ? atol(argv[2]) : 100000;
	pthread_t t[32];
	if (nc < 1 || nc > 32)
		nc = 3;
	for (int i = 0; i < nc; i++)
		pthread_create(&t[i], NULL, consumer, NULL);

	for (long v = 1; v <= items; v++) {
		pthread_mutex_lock(&m);
		while (count == QSIZE)
			fcond_wait(&not_full, &m);
		queue[(head + count) % QSIZE] = v;
		count++;
		fcond_signal(&not_empty);
		pthread_mutex_unlock(&m);
	}
	pthread_mutex_lock(&m);
	done = 1;
	fcond_broadcast(&not_empty);
	pthread_mutex_unlock(&m);
	for (int i = 0; i < nc; i++)
		pthread_join(t[i], NULL);

	long expect = items * (items + 1) / 2;
	printf("consumers=%d items=%ld consumed=%ld sum=%ld (expected %ld) sleeps=%ld\n",
	       nc, items, consumed_n, consumed_sum, expect, (long)n_sleeps);
	return consumed_sum == expect ? 0 : 1;
}
