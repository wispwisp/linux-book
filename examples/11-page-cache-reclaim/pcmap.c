// pcmap: show which pages of a file are in the page cache (via mincore(2)).
// Usage: pcmap FILE [COLUMNS]
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

int main(int argc, char **argv)
{
	if (argc < 2) {
		fprintf(stderr, "usage: %s FILE [COLUMNS]\n", argv[0]);
		return 2;
	}
	int cols = argc > 2 ? atoi(argv[2]) : 64;
	int fd = open(argv[1], O_RDONLY);
	if (fd < 0) { perror("open"); return 1; }
	struct stat st;
	if (fstat(fd, &st) < 0) { perror("fstat"); return 1; }
	long psz = sysconf(_SC_PAGESIZE);
	size_t npages = (st.st_size + psz - 1) / psz;
	if (npages == 0) { printf("%s: empty\n", argv[1]); return 0; }

	// ANCHOR: mincore
	// Mapping the file does not read it: no page faults happen here.
	void *p = mmap(NULL, st.st_size, PROT_READ, MAP_SHARED, fd, 0);
	if (p == MAP_FAILED) { perror("mmap"); return 1; }
	unsigned char *vec = malloc(npages);
	// One byte per page; bit 0 says "this page is in the page cache".
	if (mincore(p, st.st_size, vec) < 0) { perror("mincore"); return 1; }
	// ANCHOR_END: mincore

	size_t cached = 0;
	for (size_t i = 0; i < npages; i++)
		cached += vec[i] & 1;
	printf("%s: %zu pages, %zu cached (%.1f%%)\n", argv[1], npages, cached,
	       100.0 * cached / npages);

	// Each column covers an equal share of the file:
	// '#' all pages cached, '+' some, '.' none.
	if ((size_t)cols > npages)
		cols = npages;
	putchar('[');
	for (int c = 0; c < cols; c++) {
		size_t from = npages * c / cols, to = npages * (c + 1) / cols, n = 0;
		for (size_t i = from; i < to; i++)
			n += vec[i] & 1;
		putchar(n == 0 ? '.' : n == to - from ? '#' : '+');
	}
	puts("]");
	return 0;
}
