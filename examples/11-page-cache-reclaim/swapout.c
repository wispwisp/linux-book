// swapout: push our own anonymous memory to swap with MADV_PAGEOUT and
// bring it back by reading it, twice. No root needed: the advice only
// affects pages of the calling process.
// Usage: swapout [MIB]
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>

static double now(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

// Print VmRSS, RssAnon and VmSwap of this process from /proc/self/status.
static void status(const char *when)
{
	char line[256];
	long rss = 0, anon = 0, swap = 0;
	FILE *f = fopen("/proc/self/status", "r");
	while (fgets(line, sizeof(line), f)) {
		sscanf(line, "VmRSS: %ld", &rss);
		sscanf(line, "RssAnon: %ld", &anon);
		sscanf(line, "VmSwap: %ld", &swap);
	}
	fclose(f);
	printf("%-16s VmRSS %7ld KiB  RssAnon %7ld KiB  VmSwap %7ld KiB\n", when, rss, anon,
	       swap);
}

int main(int argc, char **argv)
{
	size_t mib = argc > 1 ? strtoul(argv[1], NULL, 0) : 256;
	size_t len = mib << 20;
	char *p = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (p == MAP_FAILED) { perror("mmap"); return 1; }

	// Non-zero data: the kernel does not write all-zero pages to swap at all.
	for (size_t i = 0; i < len; i += 4096)
		memset(p + i, 1 + (i >> 12) % 255, 4096);
	status("touched");

	// ANCHOR: pageout
	for (int round = 1; round <= 2; round++) {
		// Reclaim these pages right now, as if the system were short of memory.
		double t0 = now();
		if (madvise(p, len, MADV_PAGEOUT) < 0) { perror("madvise"); return 1; }
		double t1 = now();
		status("after PAGEOUT");

		// Read one byte per page: each access to a swapped-out page faults.
		struct rusage r0, r1;
		getrusage(RUSAGE_SELF, &r0);
		unsigned long sum = 0;
		for (size_t i = 0; i < len; i += 4096)
			sum += (unsigned char)p[i];
		double t2 = now();
		getrusage(RUSAGE_SELF, &r1);
		status("read back");
		printf("round %d: pageout %.1f ms, read back %.1f ms, "
		       "%ld major + %ld minor faults (sum %lu)\n",
		       round, (t1 - t0) * 1e3, (t2 - t1) * 1e3, r1.ru_majflt - r0.ru_majflt,
		       r1.ru_minflt - r0.ru_minflt, sum);
	}
	// ANCHOR_END: pageout
	return 0;
}
