/*
 * nonblock: O_NONBLOCK on a pipe, O_NONBLOCK shared through dup(),
 * O_NONBLOCK ignored by a regular file, and RWF_NOWAIT on a regular file
 * whose data is (not) in the page cache.
 * Usage: nonblock FILE   (FILE is created, should be on a disk file system)
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/uio.h>

static void report(const char *what, ssize_t n)
{
	if (n < 0)
		printf("%-40s -> -1 %s\n", what, strerrorname_np(errno));
	else
		printf("%-40s -> %zd\n", what, n);
}

int main(int argc, char **argv)
{
	static char buf[1 << 16];
	struct iovec iov = { buf, 4096 };
	int p[2], fd, copy;
	ssize_t n, total = 0;

	if (argc != 2) {
		fprintf(stderr, "usage: %s FILE\n", argv[0]);
		return 2;
	}

	// ANCHOR: pipe
	if (pipe2(p, O_NONBLOCK) < 0) {
		perror("pipe2");
		return 1;
	}
	report("read(empty pipe, O_NONBLOCK)", read(p[0], buf, 16));
	while ((n = write(p[1], buf, 4096)) > 0)
		total += n;
	printf("%-40s -> %zd bytes, then %s\n", "write() until the pipe is full",
	       total, strerrorname_np(errno));
	// ANCHOR_END: pipe

	// ANCHOR: shared
	copy = dup(p[0]);
	fcntl(p[0], F_SETFL, fcntl(p[0], F_GETFL) & ~O_NONBLOCK);
	printf("%-40s -> %s\n", "O_NONBLOCK on dup() after clearing",
	       fcntl(copy, F_GETFL) & O_NONBLOCK ? "set" : "cleared");
	// ANCHOR_END: shared

	// ANCHOR: file
	fd = open(argv[1], O_RDWR | O_CREAT | O_TRUNC | O_NONBLOCK, 0644);
	if (fd < 0) {
		perror(argv[1]);
		return 1;
	}
	memset(buf, 'x', sizeof(buf));
	if (write(fd, buf, sizeof(buf)) != sizeof(buf) || fsync(fd) < 0) {
		perror("write/fsync");
		return 1;
	}
	/* drop the clean pages of this file from the page cache */
	posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED);
	report("preadv2(file, RWF_NOWAIT), not cached", preadv2(fd, &iov, 1, 0, RWF_NOWAIT));
	report("pread(file, O_NONBLOCK), not cached", pread(fd, buf, 4096, 0));
	report("preadv2(file, RWF_NOWAIT), cached", preadv2(fd, &iov, 1, 0, RWF_NOWAIT));
	// ANCHOR_END: file
	unlink(argv[1]);
	return 0;
}
