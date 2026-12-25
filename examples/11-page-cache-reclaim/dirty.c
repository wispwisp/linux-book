// dirty: write MIB megabytes into FILE through the page cache, then fsync().
// Shows how long write() and fsync() take and how the system-wide Dirty and
// Writeback counters from /proc/meminfo change along the way.
// With STEP, also report after every STEP megabytes written.
// Usage: dirty FILE MIB [STEP]
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static double now(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

// Read one "Name: N kB" field from /proc/meminfo, in MiB.
static double meminfo(const char *name)
{
	char line[256];
	long kb = -1;
	size_t len = strlen(name);
	FILE *f = fopen("/proc/meminfo", "r");
	while (f && fgets(line, sizeof(line), f))
		if (strncmp(line, name, len) == 0 && line[len] == ':')
			kb = atol(line + len + 1);
	if (f)
		fclose(f);
	return kb / 1024.0;
}

static void show(const char *what, double t)
{
	printf("%-14s %9.1f ms   Dirty %7.1f MiB   Writeback %6.1f MiB\n", what,
	       t * 1e3, meminfo("Dirty"), meminfo("Writeback"));
}

int main(int argc, char **argv)
{
	if (argc != 3 && argc != 4) {
		fprintf(stderr, "usage: %s FILE MIB [STEP]\n", argv[0]);
		return 2;
	}
	long mib = atol(argv[2]);
	long step = argc > 3 ? atol(argv[3]) : 0;
	static char buf[1 << 20];
	memset(buf, 'x', sizeof(buf));
	int fd = open(argv[1], O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0) { perror("open"); return 1; }

	show("before", 0);
	double t0 = now(), ts = t0;
	for (long i = 0; i < mib; i++) {
		if (write(fd, buf, sizeof(buf)) != sizeof(buf)) { perror("write"); return 1; }
		if (step && (i + 1) % step == 0) {
			char label[32];
			double t = now();
			snprintf(label, sizeof(label), "%ld MiB", i + 1);
			show(label, t - ts);
			ts = t;
		}
	}
	double t1 = now();
	show("after write()", t1 - t0);
	// fsync() starts writeback of every dirty page of the file and waits for it.
	if (fsync(fd) < 0) { perror("fsync"); return 1; }
	double t2 = now();
	show("after fsync()", t2 - t1);
	close(fd);
	return 0;
}
