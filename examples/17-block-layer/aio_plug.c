/*
 * aio_plug.c - submit N adjacent 4 KiB O_DIRECT reads with Linux AIO,
 * either in one io_submit() call (the kernel plugs the batch) or one call
 * per read, and show how many requests reached the device.
 *
 * usage: aio_plug FILE N batch|single
 */
#define _GNU_SOURCE
#include <fcntl.h>
#include <linux/aio_abi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>
#include "devstat.h"

#define BS 4096

static long io_setup(unsigned nr, aio_context_t *ctx)
{
	return syscall(SYS_io_setup, nr, ctx);
}

static long io_submit(aio_context_t ctx, long n, struct iocb **iocbs)
{
	return syscall(SYS_io_submit, ctx, n, iocbs);
}

static long io_getevents(aio_context_t ctx, long min, long max,
			 struct io_event *ev)
{
	return syscall(SYS_io_getevents, ctx, min, max, ev, NULL);
}

int main(int argc, char **argv)
{
	aio_context_t ctx = 0;
	struct devstat a, b;
	dev_t dev;
	off_t size;
	int fd, n, i, batch;
	char *buf;
	struct iocb *cbs, **ptrs;
	struct io_event *ev;
	long done = 0;

	if (argc != 4) {
		fprintf(stderr, "usage: %s FILE N batch|single\n", argv[0]);
		return 2;
	}
	n = atoi(argv[2]);
	batch = strcmp(argv[3], "batch") == 0;
	fd = open(argv[1], O_RDONLY | O_DIRECT);
	if (fd < 0 || file_dev_size(fd, &dev, &size) < 0 || size < (off_t)n * BS) {
		perror(argv[1]);
		return 1;
	}
	if (posix_memalign((void **)&buf, BS, (size_t)n * BS) != 0)
		return 1;
	cbs = calloc(n, sizeof(*cbs));
	ptrs = calloc(n, sizeof(*ptrs));
	ev = calloc(n, sizeof(*ev));
	if (io_setup(n, &ctx) < 0) {
		perror("io_setup");
		return 1;
	}
	/* Block i reads file offset i * 4 KiB: all reads are adjacent. */
	for (i = 0; i < n; i++) {
		cbs[i].aio_fildes = fd;
		cbs[i].aio_lio_opcode = IOCB_CMD_PREAD;
		cbs[i].aio_buf = (unsigned long)(buf + (size_t)i * BS);
		cbs[i].aio_nbytes = BS;
		cbs[i].aio_offset = (long long)i * BS;
		ptrs[i] = &cbs[i];
	}

	devstat_read(dev, &a);
	// ANCHOR: submit
	if (batch) {
		/* One call: fs/aio.c wraps the whole loop in a blk_plug. */
		if (io_submit(ctx, n, ptrs) != n) {
			perror("io_submit");
			return 1;
		}
	} else {
		/* One call per read: every bio is dispatched on its own. */
		for (i = 0; i < n; i++)
			if (io_submit(ctx, 1, &ptrs[i]) != 1) {
				perror("io_submit");
				return 1;
			}
	}
	// ANCHOR_END: submit
	while (done < n) {
		long r = io_getevents(ctx, 1, n, ev);

		if (r < 0) {
			perror("io_getevents");
			return 1;
		}
		done += r;
	}
	devstat_read(dev, &b);

	printf("%s: %d reads of 4 KiB -> %llu requests, %llu merges, %.0f KiB per request\n",
	       batch ? "batch" : "single", n,
	       b.rd_ios - a.rd_ios, b.rd_merges - a.rd_merges,
	       b.rd_ios > a.rd_ios ?
	       (b.rd_sectors - a.rd_sectors) / 2.0 / (b.rd_ios - a.rd_ios) : 0.0);
	return 0;
}
