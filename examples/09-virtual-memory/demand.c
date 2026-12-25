// Demand paging of anonymous memory: mmap() reserves nothing, a read maps
// the shared zero page, a write allocates a private page.
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>

#define LEN (64UL << 20)	/* 64 MiB = 16384 pages */

static long rss_kb(void)
{
	char line[256];
	long kb = -1;
	FILE *f = fopen("/proc/self/status", "r");

	while (fgets(line, sizeof(line), f))
		if (sscanf(line, "VmRSS: %ld", &kb) == 1)
			break;
	fclose(f);
	return kb;
}

static void report(const char *what)
{
	static long last_flt;
	struct rusage ru;

	getrusage(RUSAGE_SELF, &ru);
	printf("%-22s VmRSS=%6ld kB  minflt +%ld\n",
	       what, rss_kb(), ru.ru_minflt - last_flt);
	last_flt = ru.ru_minflt;
}

int main(void)
{
	volatile char *p;
	long sum = 0;

	report("start");
	p = mmap(NULL, LEN, PROT_READ | PROT_WRITE,
		 MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	madvise((void *)p, LEN, MADV_NOHUGEPAGE);
	report("mmap 64 MiB");
	for (unsigned long off = 0; off < LEN; off += 4096)
		sum += p[off];			/* read: zero page */
	report("read every page");
	for (unsigned long off = 0; off < LEN; off += 4096)
		p[off] = 1;			/* write: private page */
	report("write every page");
	for (unsigned long off = 0; off < LEN; off += 4096)
		p[off] = 2;			/* already writable */
	report("write again");
	return (int)sum;
}
