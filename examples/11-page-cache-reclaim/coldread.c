// coldread: read a file twice - after evicting it from the page cache
// and again while it is cached - and compare time and block input.
// Usage: coldread FILE [BUFSIZE]
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>

static double now(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

static void pass(const char *name, int fd, char *buf, size_t bsz)
{
	struct rusage r0, r1;
	long long total = 0;
	ssize_t n;

	lseek(fd, 0, SEEK_SET);
	getrusage(RUSAGE_SELF, &r0);
	double t0 = now();
	while ((n = read(fd, buf, bsz)) > 0)
		total += n;
	double t1 = now();
	getrusage(RUSAGE_SELF, &r1);
	// ru_inblock counts 512-byte units really read from storage.
	printf("%-5s %6.1f MiB in %8.2f ms  %8.0f MiB/s  inblock %ld KiB\n", name,
	       total / 1048576.0, (t1 - t0) * 1e3, total / 1048576.0 / (t1 - t0),
	       (r1.ru_inblock - r0.ru_inblock) / 2);
}

int main(int argc, char **argv)
{
	if (argc < 2) {
		fprintf(stderr, "usage: %s FILE [BUFSIZE]\n", argv[0]);
		return 2;
	}
	size_t bsz = argc > 2 ? strtoul(argv[2], NULL, 0) : 65536;
	char *buf = malloc(bsz);
	int fd = open(argv[1], O_RDONLY);
	if (fd < 0) { perror("open"); return 1; }

	// ANCHOR: drop
	// Ask the kernel to drop clean cached pages of this file.
	// No root needed: it only affects this file.
	int err = posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED);
	if (err) { fprintf(stderr, "posix_fadvise: %d\n", err); return 1; }
	// ANCHOR_END: drop

	pass("cold", fd, buf, bsz);
	pass("warm", fd, buf, bsz);
	return 0;
}
