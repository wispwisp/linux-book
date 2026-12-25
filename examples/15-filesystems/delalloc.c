/*
 * delalloc: watch ext4 choose disk blocks for a file.
 * FIEMAP shows the extents of the file after write(), after fsync()
 * and after fallocate().  Run it on an ext4 file system.
 */
#define _GNU_SOURCE
#include <fcntl.h>
#include <linux/fiemap.h>
#include <linux/fs.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

// ANCHOR: show
static void show(int fd, const char *when)
{
	size_t sz = sizeof(struct fiemap) + 8 * sizeof(struct fiemap_extent);
	struct fiemap *fm = calloc(1, sz);

	fm->fm_length = FIEMAP_MAX_OFFSET;
	fm->fm_extent_count = 8;
	if (ioctl(fd, FS_IOC_FIEMAP, fm) < 0) {
		perror("FS_IOC_FIEMAP");
		exit(1);
	}
	printf("%s:\n", when);
	for (unsigned i = 0; i < fm->fm_mapped_extents; i++) {
		struct fiemap_extent *e = &fm->fm_extents[i];
		printf("  logical %7llu  physical %12llu  length %7llu ",
		       (unsigned long long)e->fe_logical,
		       (unsigned long long)e->fe_physical,
		       (unsigned long long)e->fe_length);
		if (e->fe_flags & FIEMAP_EXTENT_DELALLOC)
			printf(" delalloc");
		if (e->fe_flags & FIEMAP_EXTENT_UNKNOWN)
			printf(" unknown");
		if (e->fe_flags & FIEMAP_EXTENT_UNWRITTEN)
			printf(" unwritten");
		if (e->fe_flags & FIEMAP_EXTENT_LAST)
			printf(" last");
		printf("\n");
	}
	free(fm);
}
// ANCHOR_END: show

int main(int argc, char **argv)
{
	const char *path = argc > 1 ? argv[1] : "build/delalloc.tmp";
	static char buf[1 << 16];
	int fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0644);

	if (fd < 0) {
		perror(path);
		return 1;
	}
	memset(buf, 'x', sizeof(buf));
	for (int i = 0; i < 4; i++)                 /* 256 KiB of data */
		if (write(fd, buf, sizeof(buf)) != sizeof(buf)) {
			perror("write");
			return 1;
		}
	show(fd, "after write()");
	if (fsync(fd) < 0) {
		perror("fsync");
		return 1;
	}
	show(fd, "after fsync()");
	/* 1 MiB of preallocated space after the data, with a 64 KiB gap */
	if (fallocate(fd, 0, 320 << 10, 1 << 20) < 0) {
		perror("fallocate");
		return 1;
	}
	show(fd, "after fallocate(320 KiB, 1 MiB)");
	close(fd);
	unlink(path);
	return 0;
}
