/*
 * procread: how files without storage answer stat() and read().
 *
 *   procread FILE [BUFSIZE]
 *
 * Prints what stat() says about FILE, then reads it to the end with
 * read() calls of BUFSIZE bytes (default 1 MiB) and prints how many
 * bytes each call returned.
 */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/sysmacros.h>
#include <unistd.h>

// ANCHOR: main
int main(int argc, char **argv)
{
	if (argc < 2) {
		fprintf(stderr, "usage: %s FILE [BUFSIZE]\n", argv[0]);
		return 2;
	}
	size_t bufsize = argc > 2 ? strtoul(argv[2], NULL, 0) : 1 << 20;
	char *buf = malloc(bufsize);
	struct stat st;
	struct statfs sf;

	if (stat(argv[1], &st) < 0 || statfs(argv[1], &sf) < 0) {
		perror(argv[1]);
		return 1;
	}
	printf("stat: fs magic 0x%lx, dev %u:%u, ino %lu, size %lld, blocks %lld\n",
	       (unsigned long)sf.f_type, major(st.st_dev), minor(st.st_dev),
	       (unsigned long)st.st_ino, (long long)st.st_size,
	       (long long)st.st_blocks);

	int fd = open(argv[1], O_RDONLY);
	if (fd < 0) {
		perror(argv[1]);
		return 1;
	}
	size_t total = 0;
	int calls = 0;
	ssize_t n;
	printf("read(%zu):", bufsize);
	while ((n = read(fd, buf, bufsize)) > 0) {
		if (calls < 12)
			printf(" %zd", n);
		else if (calls == 12)
			printf(" ...");
		total += n;
		calls++;
	}
	if (n < 0)
		perror(" read");
	printf(" 0\n%d calls returned data, %zu bytes in total\n", calls, total);
	return 0;
}
// ANCHOR_END: main
