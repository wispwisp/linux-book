/* truncmap: why a package manager never rewrites a file in place.
 * We map a 3-page file the way ld.so maps a shared library (MAP_PRIVATE),
 * then "upgrade" it in two ways:
 *   inplace  open(O_TRUNC) + write, like "cp new old"
 *   rename   write a new file and rename(2) it over the old name
 * and look at what the old mapping sees afterwards. */
#include <fcntl.h>
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

static sigjmp_buf env;

static void on_sigbus(int sig)
{
	(void)sig;
	siglongjmp(env, 1);
}

static void write_file(const char *path, char c, int pages, int flags)
{
	long ps = sysconf(_SC_PAGESIZE);
	char *buf = malloc(ps);
	int fd = open(path, O_WRONLY | O_CREAT | flags, 0644);

	if (fd < 0 || !buf) {
		perror(path);
		exit(1);
	}
	memset(buf, c, ps);
	for (int i = 0; i < pages; i++)
		if (write(fd, buf, ps) != ps)
			exit(1);
	close(fd);
	free(buf);
}

/* Read the first byte of page i, report SIGBUS instead of dying. */
static void peek(const char *map, int i)
{
	long ps = sysconf(_SC_PAGESIZE);

	if (sigsetjmp(env, 1) == 0)
		printf("  page %d: '%c'\n", i, map[i * ps]);
	else
		printf("  page %d: SIGBUS\n", i);
}

int main(int argc, char **argv)
{
	const char *path = argc > 2 ? argv[2] : "lib.bin";
	struct sigaction sa = { .sa_handler = on_sigbus };
	long ps = sysconf(_SC_PAGESIZE);
	char tmp[4096];
	char *map;
	int fd;

	if (argc < 2 || (strcmp(argv[1], "inplace") && strcmp(argv[1], "rename"))) {
		fprintf(stderr, "usage: truncmap inplace|rename [FILE]\n");
		return 2;
	}
	sigaction(SIGBUS, &sa, NULL);
	write_file(path, 'A', 3, O_TRUNC);	/* version 1: 3 pages of 'A' */
	fd = open(path, O_RDONLY);
	map = mmap(NULL, 3 * ps, PROT_READ, MAP_PRIVATE, fd, 0);
	close(fd);		/* the mapping keeps the inode alive */
	if (map == MAP_FAILED)
		return 1;
	printf("before upgrade:\n");
	peek(map, 0);
	peek(map, 2);

	// ANCHOR: upgrade
	if (strcmp(argv[1], "inplace") == 0) {
		/* version 2 is 1 page of 'B', written over the same inode */
		write_file(path, 'B', 1, O_TRUNC);
	} else {
		/* version 2 goes to a new inode, then replaces the name */
		snprintf(tmp, sizeof(tmp), "%s.new", path);
		unlink(tmp);
		write_file(tmp, 'B', 1, O_TRUNC | O_EXCL);
		rename(tmp, path);
	}
	// ANCHOR_END: upgrade
	printf("after %s upgrade:\n", argv[1]);
	peek(map, 0);
	peek(map, 2);
	return 0;
}
