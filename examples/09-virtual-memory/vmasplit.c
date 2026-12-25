// mprotect() on part of a mapping splits the VMA; restoring the
// protection merges the pieces back.
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>

static char *base;
static size_t len;

/* print the lines of /proc/self/maps that overlap [base, base + len) */
static void show(const char *title)
{
	char line[512];
	unsigned long s, e;
	FILE *f = fopen("/proc/self/maps", "r");

	printf("%s\n", title);
	while (fgets(line, sizeof(line), f))
		if (sscanf(line, "%lx-%lx", &s, &e) == 2 &&
		    s < (uintptr_t)base + len && e > (uintptr_t)base)
			printf("  %.*s  %3lu KiB\n", 25 + 5, line, (e - s) / 1024);
	fclose(f);
}

int main(void)
{
	/* PROT_NONE guard pages around our range keep it from merging
	 * with neighbouring anonymous mappings */
	char *guard = mmap(NULL, 6 * 4096, PROT_NONE,
			   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	len = 4 * 4096;
	base = mmap(guard + 4096, len, PROT_READ | PROT_WRITE,
		    MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);

	show("after mmap (4 pages, rw):");
	mprotect(base + 4096, 4096, PROT_READ);
	show("after mprotect(page 1, r):");
	mprotect(base + 4096, 4096, PROT_READ | PROT_WRITE);
	show("after mprotect(page 1, rw):");
	munmap(base + 2 * 4096, 4096);
	show("after munmap(page 2):");
	return 0;
}
