// mkfile: create a file of N MiB filled with non-zero data and flush it to disk.
// Usage: mkfile FILE MIB
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char **argv)
{
	if (argc != 3) {
		fprintf(stderr, "usage: %s FILE MIB\n", argv[0]);
		return 2;
	}
	long mib = atol(argv[2]);
	int fd = open(argv[1], O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0) { perror("open"); return 1; }
	static char buf[1 << 20];
	for (long i = 0; i < mib; i++) {
		memset(buf, 'a' + i % 26, sizeof(buf));
		if (write(fd, buf, sizeof(buf)) != sizeof(buf)) { perror("write"); return 1; }
	}
	// Make the pages clean so that POSIX_FADV_DONTNEED can drop them later.
	if (fsync(fd) < 0) { perror("fsync"); return 1; }
	close(fd);
	return 0;
}
