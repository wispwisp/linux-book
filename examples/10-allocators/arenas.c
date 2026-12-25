/*
 * arenas: every thread allocates a block and reports which arena it came
 * from.  Non-main arenas live in 64 MiB aligned "heaps" created by mmap();
 * the arena of a chunk is found by masking its address.
 */
#define _DEFAULT_SOURCE
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define NTHREADS	8
#define HEAP_MAX	(64UL << 20)	/* HEAP_MAX_SIZE on 64-bit */

static pthread_barrier_t barrier;
static void *blocks[NTHREADS];

static void *worker(void *arg)
{
	long id = (long)arg;

	/* All threads allocate at the same moment to create contention. */
	pthread_barrier_wait(&barrier);
	blocks[id] = malloc(1000);
	pthread_barrier_wait(&barrier);	/* keep the thread alive until main reads */
	pthread_barrier_wait(&barrier);
	free(blocks[id]);
	return NULL;
}

/* Print [heap] and the mappings that belong to the arena heaps. */
static void show_maps(void)
{
	char line[512];
	FILE *f = fopen("/proc/self/maps", "r");

	while (f && fgets(line, sizeof(line), f)) {
		unsigned long lo = strtoul(line, NULL, 16);
		int in_arena = 0;

		for (int i = 0; i < NTHREADS; i++)
			if (lo >> 26 == (uintptr_t)blocks[i] >> 26)	/* same 64 MiB */
				in_arena = 1;
		if (in_arena || strstr(line, "[heap]"))
			fputs(line, stdout);
	}
	if (f)
		fclose(f);
}

int main(int argc, char **argv)
{
	pthread_t t[NTHREADS];
	void *mainblk = malloc(1000);
	char *brk_now;

	pthread_barrier_init(&barrier, NULL, NTHREADS + 1);
	for (long i = 0; i < NTHREADS; i++)
		pthread_create(&t[i], NULL, worker, (void *)i);
	pthread_barrier_wait(&barrier);
	pthread_barrier_wait(&barrier);

	brk_now = sbrk(0);
	printf("main   %p  main arena (brk heap)\n", mainblk);
	for (int i = 0; i < NTHREADS; i++) {
		uintptr_t a = (uintptr_t)blocks[i];
		size_t f = *(size_t *)(a - sizeof(size_t));

		if (!(f & 4))	/* NON_MAIN_ARENA bit clear */
			printf("thread %d %p  main arena%s\n", i, blocks[i],
			       (char *)a < brk_now ? " (brk heap)" : "");
		else
			printf("thread %d %p  arena heap at %#lx\n", i, blocks[i],
			       (unsigned long)(a & ~(HEAP_MAX - 1)));
	}

	if (argc > 1 && !strcmp(argv[1], "maps"))
		show_maps();

	pthread_barrier_wait(&barrier);
	for (int i = 0; i < NTHREADS; i++)
		pthread_join(t[i], NULL);
	free(mainblk);
	return 0;
}
