// Page faults on a file mapping: major vs minor faults, fault-around,
// MAP_POPULATE and COW of file pages in a MAP_PRIVATE mapping.
// Usage: filefault <path to a scratch file>
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <unistd.h>

#define LEN   (16UL << 20)	/* 16 MiB = 4096 pages */
#define PAGE  4096UL

static void report(const char *what)
{
	static long last_min, last_maj;
	struct rusage ru;

	getrusage(RUSAGE_SELF, &ru);
	printf("%-30s minflt +%-5ld majflt +%ld\n", what,
	       ru.ru_minflt - last_min, ru.ru_majflt - last_maj);
	last_min = ru.ru_minflt;
	last_maj = ru.ru_majflt;
}

static long touch(volatile char *p, int write)
{
	long sum = 0;

	for (unsigned long off = 0; off < LEN; off += PAGE)
		if (write)
			p[off] = 1;
		else
			sum += p[off];
	return sum;
}

int main(int argc, char **argv)
{
	const char *path = argc > 1 ? argv[1] : "filefault.dat";
	char *buf = malloc(LEN);
	int fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0644);
	char *p;

	memset(buf, 'x', LEN);
	if (fd < 0 || write(fd, buf, LEN) != (ssize_t)LEN) {
		perror(path);
		return 1;
	}
	fsync(fd);			/* clean pages can be dropped */
	posix_fadvise(fd, 0, LEN, POSIX_FADV_DONTNEED);
	report("setup");

	p = mmap(NULL, LEN, PROT_READ, MAP_PRIVATE, fd, 0);
	madvise(p, LEN, MADV_RANDOM);	/* no readahead: one read per fault */
	touch(p, 0);
	report("cold cache, MADV_RANDOM");
	munmap(p, LEN);

	p = mmap(NULL, LEN, PROT_READ, MAP_PRIVATE, fd, 0);
	touch(p, 0);
	report("warm cache, fault-around");
	munmap(p, LEN);

	p = mmap(NULL, LEN, PROT_READ, MAP_PRIVATE | MAP_POPULATE, fd, 0);
	report("MAP_POPULATE");
	touch(p, 0);
	report("read after MAP_POPULATE");
	munmap(p, LEN);

	p = mmap(NULL, LEN, PROT_READ | PROT_WRITE, MAP_PRIVATE, fd, 0);
	touch(p, 0);
	report("private rw: read");
	touch(p, 1);
	report("private rw: write (COW)");
	munmap(p, LEN);

	close(fd);
	unlink(path);
	return 0;
}
