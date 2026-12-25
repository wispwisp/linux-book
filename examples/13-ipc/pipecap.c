/* pipecap: how many bytes fit into a pipe, depending on the write size.
 * Usage: pipecap [chunk...]      fill an empty pipe with writes of `chunk` bytes
 *        pipecap -s SIZE         resize with F_SETPIPE_SZ and report the result
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static char buf[1 << 20];

// ANCHOR: fill
/* Write `chunk`-byte pieces into a non-blocking pipe until it is full. */
static void fill(size_t chunk)
{
	int fd[2];
	size_t total = 0, writes = 0;

	if (pipe2(fd, O_NONBLOCK) < 0) {
		perror("pipe2");
		exit(1);
	}
	for (;;) {
		ssize_t n = write(fd[1], buf, chunk);
		if (n < 0) {
			if (errno == EAGAIN)
				break;
			perror("write");
			exit(1);
		}
		total += n;
		writes++;
		if ((size_t)n < chunk)	/* partial write: the pipe is full now */
			break;
	}
	printf("chunk=%-6zu writes=%-6zu bytes=%-7zu capacity=%d\n",
	       chunk, writes, total, fcntl(fd[1], F_GETPIPE_SZ));
	close(fd[0]);
	close(fd[1]);
}
// ANCHOR_END: fill

static void resize(long size)
{
	int fd[2];

	if (pipe(fd) < 0) {
		perror("pipe");
		exit(1);
	}
	printf("default=%d ", fcntl(fd[0], F_GETPIPE_SZ));
	long r = fcntl(fd[0], F_SETPIPE_SZ, size);
	if (r < 0)
		printf("F_SETPIPE_SZ(%ld): %s\n", size, strerror(errno));
	else
		printf("F_SETPIPE_SZ(%ld) -> %ld\n", size, r);
}

int main(int argc, char **argv)
{
	memset(buf, 'x', sizeof(buf));
	if (argc == 3 && strcmp(argv[1], "-s") == 0) {
		resize(atol(argv[2]));
		return 0;
	}
	if (argc == 1) {
		size_t def[] = { 1, 100, 3000, 4096, 5000 };
		for (size_t i = 0; i < sizeof(def) / sizeof(def[0]); i++)
			fill(def[i]);
		return 0;
	}
	for (int i = 1; i < argc; i++)
		fill(atol(argv[i]));
	return 0;
}
