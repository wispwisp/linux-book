/*
 * trim: memory freed with free() is not always returned to the kernel.
 * One live block at the top of the heap pins everything below it;
 * malloc_trim() can still give back whole free pages with madvise().
 */
#define _DEFAULT_SOURCE
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define N	200000
#define SIZE	500

static void *blk[N];

static long rss_kb(void)
{
	char line[256];
	long kb = -1;
	FILE *f = fopen("/proc/self/status", "r");

	while (f && fgets(line, sizeof(line), f))
		if (sscanf(line, "VmRSS: %ld kB", &kb) == 1)
			break;
	if (f)
		fclose(f);
	return kb;
}

static void show(const char *what, char *heap0)
{
	printf("%-30s heap=%6zu KiB  VmRSS=%6ld kB\n", what,
	       (size_t)((char *)sbrk(0) - heap0) / 1024, rss_kb());
}

int main(void)
{
	char *heap0 = sbrk(0);
	void *last;

	// ANCHOR: main
	show("start", heap0);
	for (int i = 0; i < N; i++) {
		blk[i] = malloc(SIZE);
		memset(blk[i], 1, SIZE);
	}
	last = malloc(SIZE);		/* a live block at the very top */
	show("after 200000 x malloc(500)", heap0);
	printf("first block %p, last block %p, brk %p\n", blk[0], last, sbrk(0));

	for (int i = 0; i < N; i++)
		free(blk[i]);
	show("after free() of all but one", heap0);

	malloc_trim(0);
	show("after malloc_trim(0)", heap0);

	free(last);
	show("after free() of the last one", heap0);
	// ANCHOR_END: main
	return 0;
}
