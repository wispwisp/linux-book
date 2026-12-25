/*
 * tmpfsdemo: a tmpfs file is a set of pages and nothing else.
 *
 *   tmpfsdemo [DIR]     DIR must be on tmpfs (default /dev/shm)
 *
 * Every step prints the file's st_blocks and how many 4 KiB blocks the
 * whole tmpfs instance lost or gained according to statfs().
 */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <unistd.h>

#define MiB (1L << 20)

static const char *dir;
static long free0;

static long free_blocks(void)
{
	struct statfs sf;

	if (statfs(dir, &sf) < 0) {
		perror("statfs");
		exit(1);
	}
	return (long)sf.f_bfree * (sf.f_bsize / 4096);
}

static void report(int fd, const char *what)
{
	struct stat st;

	fstat(fd, &st);
	printf("%-34s size %5ld MiB  st_blocks %6ld  tmpfs used %+6ld blocks\n",
	       what, (long)(st.st_size / MiB), (long)st.st_blocks,
	       free0 - free_blocks());
}

static void die(const char *what)
{
	perror(what);
	exit(1);
}

int main(int argc, char **argv)
{
	char path[256];
	struct statfs sf;

	dir = argc > 1 ? argv[1] : "/dev/shm";
	if (statfs(dir, &sf) < 0)
		die(dir);
	if (sf.f_type != 0x01021994) {          /* TMPFS_MAGIC */
		fprintf(stderr, "%s is not on tmpfs\n", dir);
		return 1;
	}
	snprintf(path, sizeof(path), "%s/tmpfsdemo.%d", dir, getpid());

	// ANCHOR: steps
	free0 = free_blocks();
	int fd = open(path, O_RDWR | O_CREAT | O_EXCL, 0600);
	if (fd < 0)
		die(path);
	report(fd, "open(O_CREAT)");

	if (ftruncate(fd, 1024 * MiB) < 0)          /* size only, no pages */
		die("ftruncate");
	report(fd, "ftruncate(1 GiB)");

	static char buf[MiB];
	if (pread(fd, buf, MiB, 512 * MiB) != MiB)   /* a hole reads as zeros */
		die("pread");
	report(fd, buf[0] == 0 && !memcmp(buf, buf + 1, MiB - 1) ?
	       "pread(1 MiB in a hole): zeros" : "pread: NOT ZERO");

	memset(buf, 'x', MiB);
	for (int i = 0; i < 8; i++)                  /* each page is allocated */
		if (pwrite(fd, buf, MiB, i * MiB) != MiB)
			die("pwrite");
	report(fd, "pwrite(8 MiB at 0)");

	if (fallocate(fd, 0, 100 * MiB, 4 * MiB) < 0)
		die("fallocate");
	report(fd, "fallocate(4 MiB at 100 MiB)");

	char *p = mmap(NULL, 1024 * MiB, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	if (p == MAP_FAILED)
		die("mmap");
	p[200 * MiB] = 1;                            /* one page fault, one page */
	report(fd, "store to mmap at 200 MiB");

	off_t off = 0;
	printf("data ranges (SEEK_DATA/SEEK_HOLE):");
	while ((off = lseek(fd, off, SEEK_DATA)) >= 0) {
		off_t end = lseek(fd, off, SEEK_HOLE);
		printf(" [%ld KiB, %ld KiB)", (long)(off >> 10), (long)(end >> 10));
		off = end;
	}
	printf("\n");

	unlink(path);
	report(fd, "unlink() while open and mapped");
	munmap(p, 1024 * MiB);
	close(fd);
	printf("%-34s tmpfs used %+ld blocks\n", "munmap() + close()",
	       free0 - free_blocks());
	// ANCHOR_END: steps
	return 0;
}
