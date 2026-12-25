// fdsize.c: the descriptor table grows in powers of two and is limited
// by RLIMIT_NOFILE. FDSize in /proc/self/status is fdt->max_fds.
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <unistd.h>

static int status_fd = -1;

// Read FDSize through a descriptor opened once, so that the check itself
// does not take a new descriptor number.
static int fdsize(void)
{
	char buf[4096], *p;
	ssize_t n;

	if (status_fd < 0)
		status_fd = open("/proc/self/status", O_RDONLY);
	n = pread(status_fd, buf, sizeof(buf) - 1, 0);
	if (n <= 0)
		return -1;
	buf[n] = '\0';
	p = strstr(buf, "FDSize:");
	return p ? atoi(p + 7) : -1;
}

// ANCHOR: main
int main(void)
{
	struct rlimit rl;
	int fd, last = -1, size = fdsize();

	printf("start: FDSize=%d\n", size);
	// Open descriptors one by one and report every time the table grows.
	for (int i = 0; i < 300; i++) {
		fd = open("/dev/null", O_RDONLY);
		if (fdsize() != size) {
			printf("open() = %d: FDSize %d -> %d\n", fd, size, fdsize());
			size = fdsize();
		}
		last = fd;
	}
	printf("opened up to fd %d\n", last);

	// A far number makes the table jump at once.
	fd = dup2(0, 5000);
	printf("dup2(0, 5000) = %d: FDSize=%d\n", fd, fdsize());

	// The soft limit caps the numbers a process may use.
	getrlimit(RLIMIT_NOFILE, &rl);
	if (dup2(0, rl.rlim_cur) < 0)
		printf("dup2(0, RLIMIT_NOFILE=%lu): %s\n", (unsigned long)rl.rlim_cur,
		       strerror(errno));
	rl.rlim_cur = 64;
	setrlimit(RLIMIT_NOFILE, &rl);
	fd = open("/dev/null", O_RDONLY);
	printf("RLIMIT_NOFILE=64, all fds below 64 busy, open(): %s\n",
	       fd < 0 ? strerror(errno) : "ok");
	close(10);
	fd = open("/dev/null", O_RDONLY);
	printf("after close(10), open() = %d\n", fd);
	return 0;
}
// ANCHOR_END: main
