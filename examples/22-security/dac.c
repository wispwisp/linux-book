/* dac.c - the order of DAC checks: owner bits win, even if they deny. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int failures;

/* Try to open a path and compare the result with what we expect. */
static void try_open(const char *path, int flags, int expect_errno)
{
	int fd = open(path, flags);
	int err = fd < 0 ? errno : 0;
	struct stat st;

	if (stat(path, &st) == 0)
		printf("mode %04o  ", st.st_mode & 07777);
	else
		printf("mode ????  ");	/* stat() needs search on the dir too */
	printf("open(%s) -> %s\n",
	       (flags & O_ACCMODE) == O_RDONLY ? "O_RDONLY" : "O_WRONLY",
	       err ? strerror(err) : "ok");
	if (err != expect_errno)
		failures++;
	if (fd >= 0)
		close(fd);
}

int main(int argc, char **argv)
{
	const char *dir = argc > 1 ? argv[1] : "build";
	char file[4096], sub[4096], inner[4096];

	snprintf(file, sizeof(file), "%s/dac-file", dir);
	snprintf(sub, sizeof(sub), "%s/dac-dir", dir);
	snprintf(inner, sizeof(inner), "%s/dac-dir/f", dir);
	unlink(inner);
	rmdir(sub);
	unlink(file);

	// ANCHOR: umask
	umask(022);
	int fd = open(file, O_CREAT | O_WRONLY, 0666);	/* 0666 & ~022 = 0644 */
	close(fd);
	// ANCHOR_END: umask

	printf("-- 1. owner bits are checked first and are final\n");
	// ANCHOR: owner
	chmod(file, 0077);			/* ---rwxrwx: everyone but us */
	try_open(file, O_RDONLY, EACCES);	/* we are the owner -> denied */
	chmod(file, 0477);
	try_open(file, O_RDONLY, 0);
	try_open(file, O_WRONLY, EACCES);	/* owner has r only */
	// ANCHOR_END: owner

	printf("-- 2. deleting a file is a write to its directory\n");
	// ANCHOR: dir
	mkdir(sub, 0755);
	fd = open(inner, O_CREAT | O_WRONLY, 0666);
	close(fd);
	chmod(sub, 0555);			/* r-x: no w on the directory */
	int r = unlink(inner);
	printf("dir 0555, file 0644: unlink -> %s\n", r ? strerror(errno) : "ok");
	if (r == 0 || errno != EACCES)
		failures++;
	chmod(sub, 0755);
	chmod(inner, 0);			/* file without any bits */
	r = unlink(inner);
	printf("dir 0755, file 0000: unlink -> %s\n", r ? strerror(errno) : "ok");
	if (r != 0)
		failures++;
	// ANCHOR_END: dir

	printf("-- 3. search (x) on a directory is needed to reach its entries\n");
	fd = open(inner, O_CREAT | O_WRONLY, 0644);
	close(fd);
	chmod(sub, 0644);			/* rw-: can list names, cannot pass */
	try_open(inner, O_RDONLY, EACCES);
	chmod(sub, 0755);

	unlink(inner);
	rmdir(sub);
	unlink(file);
	return failures ? 1 : 0;
}
