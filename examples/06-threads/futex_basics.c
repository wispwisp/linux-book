// The futex system call by itself: the value check, timeouts, private vs shared
// keys, and the per-process futex hash that appears with the first thread.
#define _GNU_SOURCE
#include <errno.h>
#include <linux/futex.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#ifndef PR_FUTEX_HASH
#define PR_FUTEX_HASH 78
#define PR_FUTEX_HASH_GET_SLOTS 2
#endif

static _Atomic uint32_t word;

static long futex(_Atomic uint32_t *uaddr, int op, uint32_t val, const struct timespec *ts)
{
	return syscall(SYS_futex, uaddr, op, val, ts, NULL, 0);
}

static const char *res(long r)
{
	static char buf[64];
	if (r >= 0)
		snprintf(buf, sizeof(buf), "%ld", r);
	else
		snprintf(buf, sizeof(buf), "-1 %s", errno == EAGAIN ? "EAGAIN" :
			 errno == ETIMEDOUT ? "ETIMEDOUT" : strerror(errno));
	return buf;
}

static void *private_waiter(void *arg)
{
	(void)arg;
	struct timespec ts = { .tv_sec = 0, .tv_nsec = 300 * 1000 * 1000 };
	long r = futex(&word, FUTEX_WAIT_PRIVATE, 5, &ts);
	printf("waiter: FUTEX_WAIT_PRIVATE(word, 5) = %s\n", res(r));
	return NULL;
}

int main(void)
{
	struct timespec ts = { .tv_sec = 0, .tv_nsec = 100 * 1000 * 1000 };
	printf("futex hash slots before threads: %d\n", prctl(PR_FUTEX_HASH, PR_FUTEX_HASH_GET_SLOTS, 0, 0, 0));

	word = 1;
	printf("FUTEX_WAIT(word, 0), word=1:     %s\n", res(futex(&word, FUTEX_WAIT_PRIVATE, 0, NULL)));
	printf("FUTEX_WAIT(word, 1, 100 ms):     %s\n", res(futex(&word, FUTEX_WAIT_PRIVATE, 1, &ts)));
	printf("FUTEX_WAKE(word, 1), no waiters: %s\n", res(futex(&word, FUTEX_WAKE_PRIVATE, 1, NULL)));

	word = 5;
	pthread_t t;
	pthread_create(&t, NULL, private_waiter, NULL);
	usleep(100 * 1000);                          // let the waiter go to sleep
	printf("futex hash slots with threads:   %d\n", prctl(PR_FUTEX_HASH, PR_FUTEX_HASH_GET_SLOTS, 0, 0, 0));
	printf("FUTEX_WAKE(word, 1), shared:     %s\n", res(futex(&word, FUTEX_WAKE, 1, NULL)));
	usleep(50 * 1000);
	printf("FUTEX_WAKE(word, 1), private:    %s\n", res(futex(&word, FUTEX_WAKE_PRIVATE, 1, NULL)));
	pthread_join(t, NULL);
	return 0;
}
