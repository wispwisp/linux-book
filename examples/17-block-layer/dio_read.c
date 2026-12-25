/*
 * dio_read.c - read a file with a given block size and show how the block
 * layer turned these reads into requests (from /sys/dev/block/M:m/stat).
 *
 * usage: dio_read FILE BS COUNT [direct|buffered] [seq|rand]
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "devstat.h"

static double now_us(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1e6 + ts.tv_nsec / 1e3;
}

static size_t parse_size(const char *s)
{
	char *end;
	size_t v = strtoul(s, &end, 10);

	if (*end == 'k' || *end == 'K')
		v <<= 10;
	else if (*end == 'm' || *end == 'M')
		v <<= 20;
	return v;
}

int main(int argc, char **argv)
{
	struct devstat a, b;
	dev_t dev;
	off_t size;
	size_t bs;
	long count, i, nblocks;
	int direct = 1, rnd = 0, fd;
	void *buf;
	double t0, t1;

	if (argc < 4) {
		fprintf(stderr, "usage: %s FILE BS COUNT [direct|buffered] [seq|rand]\n",
			argv[0]);
		return 2;
	}
	bs = parse_size(argv[2]);
	count = atol(argv[3]);
	if (argc > 4 && strcmp(argv[4], "buffered") == 0)
		direct = 0;
	if (argc > 5 && strcmp(argv[5], "rand") == 0)
		rnd = 1;

	fd = open(argv[1], O_RDONLY | (direct ? O_DIRECT : 0));
	if (fd < 0 || file_dev_size(fd, &dev, &size) < 0) {
		perror(argv[1]);
		return 1;
	}
	nblocks = size / bs;
	if (nblocks < 1) {
		fprintf(stderr, "file is smaller than one block\n");
		return 1;
	}
	/* O_DIRECT needs a buffer aligned to the logical block size. */
	if (posix_memalign(&buf, 4096, bs) != 0)
		return 1;
	/* Drop this file from the page cache so buffered reads hit the disk. */
	posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED);
	srand(42);

	// ANCHOR: measure
	if (devstat_read(dev, &a) < 0) {
		perror("devstat");
		return 1;
	}
	t0 = now_us();
	for (i = 0; i < count; i++) {
		long blk = rnd ? rand() % nblocks : i % nblocks;
		ssize_t n = pread(fd, buf, bs, (off_t)blk * bs);

		if (n < 0) {
			perror("pread");
			return 1;
		}
	}
	t1 = now_us();
	devstat_read(dev, &b);

	unsigned long long ios = b.rd_ios - a.rd_ios;
	unsigned long long merges = b.rd_merges - a.rd_merges;
	unsigned long long sect = b.rd_sectors - a.rd_sectors;
	unsigned long long ticks = b.rd_ticks - a.rd_ticks;
	// ANCHOR_END: measure

	printf("device %u:%u, %s %s reads of %zu bytes x %ld\n",
	       major(dev), minor(dev),
	       rnd ? "random" : "sequential", direct ? "O_DIRECT" : "buffered",
	       bs, count);
	printf("  syscalls        : %ld, %.1f us per pread\n",
	       count, (t1 - t0) / count);
	printf("  read requests   : %llu (merged bios: %llu)\n", ios, merges);
	printf("  sectors read    : %llu (%.1f MiB)\n", sect, sect / 2048.0);
	if (ios) {
		printf("  avg request size: %.1f KiB\n", sect / 2.0 / ios);
		printf("  avg device time : %.3f ms per request\n",
		       (double)ticks / ios);
	}
	free(buf);
	close(fd);
	return 0;
}
