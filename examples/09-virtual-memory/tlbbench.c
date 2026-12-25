// Pointer chase through N pages, one access per page, in random order.
// Compares 4 KiB pages with transparent huge pages (2 MiB).
// Usage: tlbbench <MiB> [huge]
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>

#define PAGE 4096UL

static double now(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

static size_t line(size_t page)
{
	return ((page * 2654435761UL) >> 11) % (PAGE / 64) * 64;
}

static size_t smaps_anon_huge(void *addr)
{
	char line[256];
	unsigned long start, end;
	size_t kb = 0;
	int in = 0;
	FILE *f = fopen("/proc/self/smaps", "r");

	while (fgets(line, sizeof(line), f)) {
		if (sscanf(line, "%lx-%lx ", &start, &end) == 2)
			in = (uintptr_t)addr >= start && (uintptr_t)addr < end;
		else if (in && sscanf(line, "AnonHugePages: %zu", &kb) == 1)
			break;
	}
	fclose(f);
	return kb;
}

int main(int argc, char **argv)
{
	size_t mib = argc > 1 ? strtoul(argv[1], NULL, 0) : 256;
	int huge = argc > 2 && !strcmp(argv[2], "huge");
	size_t len = mib << 20, npages = len / PAGE;
	/* 2 MiB alignment lets THP cover the whole region */
	char *raw = mmap(NULL, len + (2UL << 20), PROT_READ | PROT_WRITE,
			 MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	char *p = (char *)(((uintptr_t)raw + (2UL << 20) - 1) & ~((2UL << 20) - 1));

	madvise(p, len, huge ? MADV_HUGEPAGE : MADV_NOHUGEPAGE);
	memset(p, 0, len);

	/* random cyclic order of pages; the link lives at a pseudo-random
	 * cache line, so that all cache sets are used with any page size */
	size_t *order = malloc(npages * sizeof(*order));
	for (size_t i = 0; i < npages; i++)
		order[i] = i;
	srand(1);
	for (size_t i = npages - 1; i > 0; i--) {
		size_t j = (size_t)rand() % (i + 1), t = order[i];
		order[i] = order[j];
		order[j] = t;
	}
	for (size_t i = 0; i < npages; i++) {
		size_t from = order[i], to = order[(i + 1) % npages];
		void **slot = (void **)(p + from * PAGE + line(from));
		*slot = p + to * PAGE + line(to);
	}
	free(order);

	// ANCHOR: chase
	/* best of 5 runs: the machine may be busy with other work */
	const size_t steps = 10 * 1000 * 1000;
	void **cur = (void **)(p + line(0));
	double best = 1e9;
	for (int run = 0; run < 5; run++) {
		double t0 = now();
		for (size_t i = 0; i < steps; i++)
			cur = *cur;
		double t = now() - t0;
		if (t < best)
			best = t;
	}
	// ANCHOR_END: chase

	printf("%4zu MiB %-5s AnonHugePages=%7zu kB  %.1f ns/access%s\n",
	       mib, huge ? "huge" : "4k", smaps_anon_huge(p),
	       best * 1e9 / steps, cur ? "" : " ");
	return 0;
}
