// race.c - lost updates on a shared counter.
// Usage: race MODE [THREADS] [ITERATIONS]
//   MODE: plain - counter++ on a volatile long (load, add, store)
//         inc   - a single "incq" instruction without the lock prefix
//         lock  - "lock incq": an atomic read-modify-write
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static volatile long counter;
static long iterations = 1000000;
static const char *mode;

static void *worker(void *arg)
{
	(void)arg;
	if (strcmp(mode, "plain") == 0) {
		for (long i = 0; i < iterations; i++)
			counter++;
	} else if (strcmp(mode, "inc") == 0) {
		for (long i = 0; i < iterations; i++)
			asm volatile("incq %0" : "+m"(counter));
	} else {
		for (long i = 0; i < iterations; i++)
			asm volatile("lock incq %0" : "+m"(counter));
	}
	return NULL;
}

int main(int argc, char **argv)
{
	if (argc < 2) {
		fprintf(stderr, "usage: %s plain|inc|lock [threads] [iterations]\n", argv[0]);
		return 2;
	}
	mode = argv[1];
	int nthreads = argc > 2 ? atoi(argv[2]) : 4;
	if (argc > 3)
		iterations = atol(argv[3]);

	pthread_t th[64];
	if (nthreads < 1 || nthreads > 64)
		return 2;
	for (int i = 0; i < nthreads; i++)
		pthread_create(&th[i], NULL, worker, NULL);
	for (int i = 0; i < nthreads; i++)
		pthread_join(th[i], NULL);

	long expected = nthreads * iterations;
	printf("%-5s threads=%d expected=%ld got=%ld lost=%ld (%.1f%%)\n",
	       mode, nthreads, expected, counter, expected - counter,
	       100.0 * (expected - counter) / expected);
	return 0;
}
