// Overcommit accounting: which mmap() calls are charged against the
// commit limit and which are refused in the default heuristic mode.
#define _GNU_SOURCE
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>

static long meminfo_kb(const char *key)
{
	char line[256];
	long kb = -1;
	size_t n = strlen(key);
	FILE *f = fopen("/proc/meminfo", "r");

	while (fgets(line, sizeof(line), f))
		if (!strncmp(line, key, n) && line[n] == ':') {
			sscanf(line + n + 1, "%ld", &kb);
			break;
		}
	fclose(f);
	return kb;
}

static void try(const char *what, size_t len, int prot, int flags)
{
	long before = meminfo_kb("Committed_AS");
	void *p = mmap(NULL, len, prot, MAP_PRIVATE | MAP_ANONYMOUS | flags, -1, 0);
	long after = meminfo_kb("Committed_AS");

	printf("%-34s %s", what, p == MAP_FAILED ? strerror(errno) : "ok");
	if (p != MAP_FAILED) {
		/* other processes change Committed_AS too: show it in GiB */
		printf(", Committed_AS %+ld GiB", (after - before) >> 20);
		munmap(p, len);
	}
	printf("\n");
}

int main(void)
{
	long ram = meminfo_kb("MemTotal"), swap = meminfo_kb("SwapTotal");
	size_t gib = 1UL << 30;
	size_t total = (size_t)(ram + swap) << 10;

	printf("RAM + swap = %ld GiB\n", (ram + swap) >> 20);
	try("rw, 8 GiB", 8 * gib, PROT_READ | PROT_WRITE, 0);
	try("rw, RAM + swap + 1 GiB", total + gib, PROT_READ | PROT_WRITE, 0);
	try("rw, MAP_NORESERVE, 64 GiB", 64 * gib, PROT_READ | PROT_WRITE, MAP_NORESERVE);
	try("read-only, 64 GiB", 64 * gib, PROT_READ, 0);
	try("rw, MAP_NORESERVE, 64 TiB", 65536 * gib, PROT_READ | PROT_WRITE, MAP_NORESERVE);
	return 0;
}
