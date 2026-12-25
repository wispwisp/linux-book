// rwpath.c: what vfs_read() checks before it calls the file system,
// and what it counts in /proc/self/io afterwards.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

// Read rchar and syscr from /proc/self/io.
static void io_counters(long long *rchar, long long *syscr)
{
	char buf[512], *p;
	int fd = open("/proc/self/io", O_RDONLY);
	ssize_t n = read(fd, buf, sizeof(buf) - 1);

	close(fd);
	buf[n > 0 ? n : 0] = '\0';
	p = strstr(buf, "rchar:");
	*rchar = p ? atoll(p + 6) : -1;
	p = strstr(buf, "syscr:");
	*syscr = p ? atoll(p + 6) : -1;
}

// Run read() on fd 'loops' times with a 100-byte buffer, report the deltas.
static void count(const char *what, int fd, int loops)
{
	long long r0, s0, r1, s1;
	char buf[100];

	io_counters(&r0, &s0);
	for (int i = 0; i < loops; i++)
		if (read(fd, buf, sizeof(buf)) < 0)
			perror("read");
	io_counters(&r1, &s1);
	// Reading /proc/self/io itself is one more read() of some bytes.
	printf("%-28s syscr %+lld  rchar %+lld\n", what, s1 - s0, r1 - r0);
}

static void try_read(const char *what, int fd)
{
	char buf[16];
	ssize_t n = read(fd, buf, sizeof(buf));

	printf("%-28s read() -> %s\n", what, n >= 0 ? "ok" : strerror(errno));
}

// ANCHOR: main
int main(void)
{
	int zero = open("/dev/zero", O_RDONLY);
	int null = open("/dev/null", O_RDONLY);
	int wronly = open("/dev/zero", O_WRONLY);
	int opath = open("/etc/passwd", O_PATH);
	int dir = open("/etc", O_RDONLY | O_DIRECTORY);
	int file = open("/etc/passwd", O_RDONLY);
	int p[2];
	char c;

	printf("counters (vfs_read: inc_syscr always, add_rchar if ret > 0)\n");
	count("10 x read(/dev/zero, 100)", zero, 10);
	count("10 x read(/dev/null, 100)", null, 10);

	printf("checks before the file system is called\n");
	try_read("O_WRONLY file", wronly);
	try_read("O_PATH file", opath);
	try_read("directory", dir);

	printf("position: f_pos, pread() and streams\n");
	if (pread(file, &c, 1, 100) == 1)
		printf("%-28s f_pos still %ld\n", "pread(file, 1, offset 100)",
		       (long)lseek(file, 0, SEEK_CUR));
	if (pipe(p) < 0)
		return 1;
	printf("%-28s %s\n", "lseek(pipe)", lseek(p[0], 0, SEEK_CUR) < 0 ? strerror(errno) : "ok");
	printf("%-28s %s\n", "pread(pipe)", pread(p[0], &c, 1, 0) < 0 ? strerror(errno) : "ok");
	return 0;
}
// ANCHOR_END: main
