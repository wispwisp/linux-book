// ratrace: watch readahead grow. Evict FILE from the page cache, then read it
// 4 KiB at a time (sequentially or at random offsets) and after each read
// print how many pages of the file are in the page cache.
// Usage: ratrace FILE [seq|rand] [READS]
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

static size_t cached_pages(void *map, size_t len, unsigned char *vec)
{
	size_t n = 0, np = (len + 4095) / 4096;
	if (mincore(map, len, vec) < 0) { perror("mincore"); exit(1); }
	for (size_t i = 0; i < np; i++)
		n += vec[i] & 1;
	return n;
}

int main(int argc, char **argv)
{
	if (argc < 2) {
		fprintf(stderr, "usage: %s FILE [seq|rand] [READS]\n", argv[0]);
		return 2;
	}
	int rnd = argc > 2 && strcmp(argv[2], "rand") == 0;
	int reads = argc > 3 ? atoi(argv[3]) : 40;
	int fd = open(argv[1], O_RDONLY);
	if (fd < 0) { perror("open"); return 1; }
	struct stat st;
	fstat(fd, &st);
	size_t np = st.st_size / 4096;
	void *map = mmap(NULL, st.st_size, PROT_READ, MAP_SHARED, fd, 0);
	unsigned char *vec = malloc(np + 1);
	char buf[4096];

	posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED);
	printf("before: %zu pages cached\n", cached_pages(map, st.st_size, vec));
	srandom(1);
	size_t prev = 0;
	for (int i = 0; i < reads; i++) {
		size_t page = rnd ? (size_t)random() % np : (size_t)i;
		if (pread(fd, buf, sizeof(buf), page * 4096) != sizeof(buf)) {
			perror("pread");
			return 1;
		}
		// Let asynchronous readahead I/O complete before looking.
		usleep(2000);
		size_t c = cached_pages(map, st.st_size, vec);
		// Print only reads that changed the picture.
		if (c != prev)
			printf("read page %6zu -> %6zu pages cached (+%zu)\n", page, c, c - prev);
		prev = c;
	}
	return 0;
}
