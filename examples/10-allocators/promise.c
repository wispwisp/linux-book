/*
 * promise: overcommit seen from malloc().  In the default heuristic mode
 * (vm.overcommit_memory = 0) the kernel checks every request on its own:
 * one block larger than RAM + swap is refused, but many blocks that are
 * each smaller are all granted, even if their sum is far above that.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sysinfo.h>

static long meminfo(const char *key)
{
	char line[256];
	long kb = -1;
	size_t n = strlen(key);
	FILE *f = fopen("/proc/meminfo", "r");

	while (f && fgets(line, sizeof(line), f))
		if (!strncmp(line, key, n) && line[n] == ':') {
			kb = atol(line + n + 1);
			break;
		}
	if (f)
		fclose(f);
	return kb;
}

int main(void)
{
	struct sysinfo si;
	sysinfo(&si);
	size_t total = (si.totalram + si.totalswap) * si.mem_unit;
	size_t big = total + (1UL << 30);
	size_t part = total / 2;
	long c0 = meminfo("Committed_AS");
	void *p[8];

	// ANCHOR: main
	printf("RAM + swap         %zu MiB\n", total >> 20);
	errno = 0;
	void *huge = malloc(big);
	printf("%-24s -> %p (%s)\n", "malloc(RAM + swap + 1G)", huge, strerror(errno));
	free(huge);

	for (int i = 0; i < 8; i++) {
		char label[32];

		p[i] = malloc(part);
		snprintf(label, sizeof(label), "malloc(%zu MiB) #%d", part >> 20, i + 1);
		printf("%-24s -> %p\n", label, p[i]);
	}
	long c1 = meminfo("Committed_AS");
	printf("granted in total   %zu MiB\n", 8 * (part >> 20));
	printf("Committed_AS       %+ld MiB\n", (c1 - c0) >> 10);
	printf("CommitLimit        %ld MiB\n", meminfo("CommitLimit") >> 10);
	// ANCHOR_END: main

	for (int i = 0; i < 8; i++)
		free(p[i]);
	return 0;
}
