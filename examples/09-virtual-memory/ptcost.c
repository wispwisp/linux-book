// How much memory do page tables take? Touch 512 pages densely and sparsely
// and compare VmRSS and VmPTE from /proc/self/status.
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>

#define PAGE  4096UL
#define NPAGE 512UL

static void status(const char *when)
{
	char line[256];
	FILE *f = fopen("/proc/self/status", "r");

	printf("%-28s", when);
	while (fgets(line, sizeof(line), f))
		if (!strncmp(line, "VmRSS:", 6) || !strncmp(line, "VmPTE:", 6)) {
			line[strcspn(line, "\n")] = 0;
			printf("  %s", line);
		}
	printf("\n");
	fclose(f);
}

static char *map(size_t len)
{
	char *p = mmap(NULL, len, PROT_READ | PROT_WRITE,
		       MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
	madvise(p, len, MADV_NOHUGEPAGE);	/* keep it at 4 KiB pages */
	return p;
}

int main(int argc, char **argv)
{
	/* stride 4 KiB: 512 pages share one PTE table;
	 * stride 2 MiB: every page needs its own PTE table */
	size_t stride = (argc > 1 && !strcmp(argv[1], "sparse")) ? 512 * PAGE : PAGE;
	char *p = map(NPAGE * stride);

	status("before");
	for (size_t i = 0; i < NPAGE; i++)
		p[i * stride] = 1;
	printf("touched %lu pages, stride %lu KiB\n", NPAGE, stride / 1024);
	status("after");
	return 0;
}
