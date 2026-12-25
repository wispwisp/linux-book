// thp: touch an anonymous region with and without MADV_HUGEPAGE and compare
// page faults, AnonHugePages and the speed of random accesses.
// Usage: thp [MIB] [plain|huge]
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <time.h>

#define HPAGE (2UL << 20)

static double now(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

// AnonHugePages of this process, from /proc/self/smaps_rollup, in KiB.
static long anon_huge_kb(void)
{
	char line[256];
	long kb = 0;
	FILE *f = fopen("/proc/self/smaps_rollup", "r");
	while (f && fgets(line, sizeof(line), f))
		sscanf(line, "AnonHugePages: %ld", &kb);
	if (f)
		fclose(f);
	return kb;
}

int main(int argc, char **argv)
{
	size_t mib = argc > 1 ? strtoul(argv[1], NULL, 0) : 512;
	int huge = argc > 2 && strcmp(argv[2], "huge") == 0;
	size_t len = mib << 20;

	// ANCHOR: align
	// Over-allocate and round up: a PMD mapping needs a 2 MiB aligned address.
	char *raw = mmap(NULL, len + HPAGE, PROT_READ | PROT_WRITE,
			 MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (raw == MAP_FAILED) { perror("mmap"); return 1; }
	char *p = (char *)(((uintptr_t)raw + HPAGE - 1) & ~(HPAGE - 1));
	// MADV_HUGEPAGE sets VM_HUGEPAGE: in "madvise" mode THP is used only here.
	if (madvise(p, len, huge ? MADV_HUGEPAGE : MADV_NOHUGEPAGE) < 0) {
		perror("madvise");
		return 1;
	}
	// ANCHOR_END: align

	struct rusage r0, r1;
	getrusage(RUSAGE_SELF, &r0);
	double t0 = now();
	for (size_t i = 0; i < len; i += 4096)
		p[i] = 1;
	double t1 = now();
	getrusage(RUSAGE_SELF, &r1);

	// Random 8-byte reads all over the region: mostly TLB misses.
	uint64_t x = 88172645463325252ULL, sum = 0;
	size_t n = 20000000;
	double t2 = now();
	for (size_t i = 0; i < n; i++) {
		x ^= x << 13; x ^= x >> 7; x ^= x << 17;
		sum += p[(x % (len / 8)) * 8];
	}
	double t3 = now();

	printf("%-5s %zu MiB: %6ld faults, touch %7.1f ms, AnonHugePages %7ld KiB, "
	       "random read %5.1f ns (sum %lu)\n",
	       huge ? "huge" : "plain", mib, r1.ru_minflt - r0.ru_minflt, (t1 - t0) * 1e3,
	       anon_huge_kb(), (t3 - t2) * 1e9 / n, (unsigned long)sum);
	return 0;
}
