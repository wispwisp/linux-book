/* psync: two processes increment a counter in shared memory.
 * Usage: psync none|mutex [ITERATIONS]
 * "mutex" protects the counter with a PTHREAD_PROCESS_SHARED mutex that
 * lives in the same shared mapping; it is a futex underneath.
 */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

// ANCHOR: shared
struct shared {
	pthread_mutex_t lock;
	long counter;
};

static struct shared *make_shared(void)
{
	/* MAP_SHARED | MAP_ANONYMOUS: a shmem file without a name; fork() keeps it shared */
	struct shared *s = mmap(NULL, sizeof(*s), PROT_READ | PROT_WRITE,
				MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	if (s == MAP_FAILED)
		return NULL;
	pthread_mutexattr_t a;
	pthread_mutexattr_init(&a);
	pthread_mutexattr_setpshared(&a, PTHREAD_PROCESS_SHARED);
	pthread_mutex_init(&s->lock, &a);
	return s;
}
// ANCHOR_END: shared

int main(int argc, char **argv)
{
	int use_lock = argc > 1 && strcmp(argv[1], "mutex") == 0;
	long n = argc > 2 ? atol(argv[2]) : 1000000;
	struct shared *s = make_shared();

	if (!s) {
		perror("mmap");
		return 1;
	}
	for (int i = 0; i < 2; i++) {
		if (fork() == 0) {
			for (long k = 0; k < n; k++) {
				if (use_lock)
					pthread_mutex_lock(&s->lock);
				/* volatile: force a real load and store every time */
				(*(volatile long *)&s->counter)++;
				if (use_lock)
					pthread_mutex_unlock(&s->lock);
			}
			_exit(0);
		}
	}
	while (wait(NULL) > 0)
		;
	printf("%-5s expected=%ld counter=%ld\n", use_lock ? "mutex" : "none", 2 * n,
	       s->counter);
	return 0;
}
