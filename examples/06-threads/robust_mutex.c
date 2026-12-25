// A thread dies holding a mutex. With a robust mutex the kernel marks the
// futex word FUTEX_OWNER_DIED and the next locker gets EOWNERDEAD;
// with a normal mutex the next locker would wait forever.
#define _GNU_SOURCE
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static pthread_mutex_t robust, normal = PTHREAD_MUTEX_INITIALIZER;

static void *die_holding(void *arg)
{
	(void)arg;
	pthread_mutex_lock(&robust);
	pthread_mutex_lock(&normal);
	printf("thread %d: locked both, word=%#x, exiting without unlock\n", gettid(),
	       (unsigned)robust.__data.__lock);
	return NULL;                 // the thread ends, the mutexes stay locked
}

int main(void)
{
	pthread_mutexattr_t a;
	pthread_mutexattr_init(&a);
	pthread_mutexattr_setrobust(&a, PTHREAD_MUTEX_ROBUST);
	pthread_mutex_init(&robust, &a);

	pthread_t t;
	pthread_create(&t, NULL, die_holding, NULL);
	pthread_join(t, NULL);
	printf("after exit: robust word=%#x (FUTEX_OWNER_DIED=0x40000000)\n",
	       (unsigned)robust.__data.__lock);

	int r = pthread_mutex_lock(&robust);
	printf("lock(robust): %s\n", r == EOWNERDEAD ? "EOWNERDEAD" : strerror(r));
	if (r == EOWNERDEAD) {
		pthread_mutex_consistent(&robust);   // the data is repaired: mark it usable
		pthread_mutex_unlock(&robust);
		r = pthread_mutex_lock(&robust);
		printf("lock(robust) again: %s\n", r == 0 ? "ok" : strerror(r));
		pthread_mutex_unlock(&robust);
	}

	struct timespec ts;
	clock_gettime(CLOCK_REALTIME, &ts);
	ts.tv_sec += 1;
	r = pthread_mutex_timedlock(&normal, &ts);
	printf("timedlock(normal): %s\n", r == ETIMEDOUT ? "ETIMEDOUT" : strerror(r));
	return 0;
}
