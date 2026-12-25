// mapread: evict FILE from the page cache, then touch every page of a
// MAP_SHARED mapping of it and count major and minor page faults.
// Usage: mapread FILE [normal|random|sequential]
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

int main(int argc, char **argv)
{
	if (argc < 2) {
		fprintf(stderr, "usage: %s FILE [normal|random|sequential]\n", argv[0]);
		return 2;
	}
	int advice = MADV_NORMAL;
	if (argc > 2 && strcmp(argv[2], "random") == 0)
		advice = MADV_RANDOM;
	if (argc > 2 && strcmp(argv[2], "sequential") == 0)
		advice = MADV_SEQUENTIAL;

	int fd = open(argv[1], O_RDONLY);
	if (fd < 0) { perror("open"); return 1; }
	struct stat st;
	fstat(fd, &st);
	posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED);

	volatile const char *p = mmap(NULL, st.st_size, PROT_READ, MAP_SHARED, fd, 0);
	if (p == MAP_FAILED) { perror("mmap"); return 1; }
	// MADV_RANDOM sets VM_RAND_READ, MADV_SEQUENTIAL sets VM_SEQ_READ on the VMA.
	madvise((void *)p, st.st_size, advice);

	struct rusage r0, r1;
	getrusage(RUSAGE_SELF, &r0);
	unsigned long sum = 0;
	for (off_t off = 0; off < st.st_size; off += 4096)
		sum += p[off];
	getrusage(RUSAGE_SELF, &r1);
	printf("%ld pages touched: %ld major faults, %ld minor faults (sum %lu)\n",
	       (long)(st.st_size / 4096), r1.ru_majflt - r0.ru_majflt,
	       r1.ru_minflt - r0.ru_minflt, sum);
	return 0;
}
