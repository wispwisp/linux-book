// rcutoy.c - a toy QSBR-style RCU in user space, compared with a rwlock
// and with an "update without waiting" variant.
//   readers: read a shared config through a pointer and check that b == 2 * a
//   writer:  publishes a new config every few microseconds and frees the old one
// Usage: rcutoy rcu|nowait|rwlock [READERS] [MILLISECONDS]
#define _GNU_SOURCE
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

struct config {
	long a;
	long b;                 /* always 2 * a while the config is live */
};

#define MAX_READERS 64

static struct config *gp;               /* the RCU-protected pointer */
static pthread_rwlock_t rwlock = PTHREAD_RWLOCK_INITIALIZER;
static volatile int stop;
static int nreaders;
static enum { M_RCU, M_NOWAIT, M_RWLOCK } mode;

// ANCHOR: qsbr
/* global grace-period counter and the last value each reader has seen */
static _Alignas(64) unsigned long gp_ctr = 1;
static struct {
	_Alignas(64) unsigned long seen;
	long reads, errors;
} reader[MAX_READERS];

/* a reader says "I hold no references to RCU-protected data right now" */
static inline void quiescent_state(int id)
{
	__atomic_store_n(&reader[id].seen, __atomic_load_n(&gp_ctr, __ATOMIC_ACQUIRE),
			 __ATOMIC_RELEASE);
}

/* wait until every reader has passed through a quiescent state */
static void synchronize_rcu(void)
{
	unsigned long target = __atomic_add_fetch(&gp_ctr, 1, __ATOMIC_SEQ_CST);

	for (int i = 0; i < nreaders; i++)
		while (__atomic_load_n(&reader[i].seen, __ATOMIC_ACQUIRE) < target)
			__builtin_ia32_pause();
}
// ANCHOR_END: qsbr

// ANCHOR: reader
static void *reader_fn(void *arg)
{
	int id = (int)(long)arg;
	long reads = 0, errors = 0;

	while (!stop) {
		for (int k = 0; k < 100; k++) {
			struct config *p;
			long a, b;

			if (mode == M_RWLOCK) {
				pthread_rwlock_rdlock(&rwlock);
				p = gp;
				a = p->a;
				b = p->b;
				pthread_rwlock_unlock(&rwlock);
			} else {
				/* rcu_read_lock() is empty in QSBR */
				p = __atomic_load_n(&gp, __ATOMIC_CONSUME);  /* rcu_dereference() */
				a = __atomic_load_n(&p->a, __ATOMIC_RELAXED);
				b = __atomic_load_n(&p->b, __ATOMIC_RELAXED);
				/* rcu_read_unlock() is empty too */
			}
			if (b != 2 * a)
				errors++;
			reads++;
		}
		if (mode != M_RWLOCK)
			quiescent_state(id);
	}
	/* an exiting reader must not hold up grace periods forever */
	__atomic_store_n(&reader[id].seen, ~0UL, __ATOMIC_RELEASE);
	reader[id].reads = reads;
	reader[id].errors = errors;
	return NULL;
}
// ANCHOR_END: reader

// ANCHOR: writer
static long update(long k)
{
	struct config *newp = malloc(sizeof(*newp)), *old;

	newp->a = k;
	newp->b = 2 * k;
	if (mode == M_RWLOCK) {
		pthread_rwlock_wrlock(&rwlock);
		old = gp;
		gp = newp;
		pthread_rwlock_unlock(&rwlock);
	} else {
		old = gp;
		__atomic_store_n(&gp, newp, __ATOMIC_RELEASE);      /* rcu_assign_pointer() */
		if (mode == M_RCU)
			synchronize_rcu();
	}
	/* poison the old version: a reader that still uses it will notice */
	__atomic_store_n(&old->a, -1, __ATOMIC_RELAXED);
	__atomic_store_n(&old->b, 1, __ATOMIC_RELAXED);
	free(old);
	return k + 1;
}
// ANCHOR_END: writer

int main(int argc, char **argv)
{
	if (argc < 2) {
		fprintf(stderr, "usage: %s rcu|nowait|rwlock [readers] [ms]\n", argv[0]);
		return 2;
	}
	mode = strcmp(argv[1], "rcu") == 0 ? M_RCU :
	       strcmp(argv[1], "nowait") == 0 ? M_NOWAIT : M_RWLOCK;
	nreaders = argc > 2 ? atoi(argv[2]) : 4;
	int ms = argc > 3 ? atoi(argv[3]) : 1000;
	if (nreaders < 1 || nreaders > MAX_READERS)
		return 2;

	gp = calloc(1, sizeof(*gp));
	pthread_t th[MAX_READERS];
	for (int i = 0; i < nreaders; i++)
		pthread_create(&th[i], NULL, reader_fn, (void *)(long)i);

	struct timespec t0, t;
	long k = 1, updates = 0;
	clock_gettime(CLOCK_MONOTONIC, &t0);
	do {
		k = update(k);
		updates++;
		usleep(10);
		clock_gettime(CLOCK_MONOTONIC, &t);
	} while ((t.tv_sec - t0.tv_sec) * 1000 + (t.tv_nsec - t0.tv_nsec) / 1000000 < ms);
	stop = 1;

	long reads = 0, errors = 0;
	for (int i = 0; i < nreaders; i++) {
		pthread_join(th[i], NULL);
		reads += reader[i].reads;
		errors += reader[i].errors;
	}
	printf("%-6s readers=%d reads/s=%.1fM updates=%ld bad_reads=%ld\n",
	       argv[1], nreaders, reads / (ms / 1000.0) / 1e6, updates, errors);
	free(gp);
	return 0;
}
