/* One process, two worlds: time spent in user space vs in the kernel. */
#include <fcntl.h>
#include <stdio.h>
#include <sys/resource.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

static double now(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

static double tv(struct timeval t) { return t.tv_sec + t.tv_usec / 1e6; }

/* Print user/system CPU time and context switches accumulated since *prev. */
static void report(const char *phase, struct rusage *prev)
{
	struct rusage ru;

	getrusage(RUSAGE_SELF, &ru);
	printf("%-22s user %.2f s  sys %.2f s  voluntary cs %ld\n", phase,
	       tv(ru.ru_utime) - tv(prev->ru_utime), tv(ru.ru_stime) - tv(prev->ru_stime),
	       ru.ru_nvcsw - prev->ru_nvcsw);
	*prev = ru;
}

int main(void)
{
	static char buf[1 << 16];
	struct rusage prev;
	volatile unsigned long x = 0;
	double t;
	int fd = open("/dev/zero", O_RDONLY);

	if (fd < 0)
		return 1;
	getrusage(RUSAGE_SELF, &prev);

	// ANCHOR: phases
	/* Phase 1: pure computation, never enters the kernel on purpose. */
	for (t = now(); now() - t < 0.5;)
		for (int i = 0; i < 100000; i++)
			x += i;
	report("loop in user space", &prev);

	/* Phase 2: read() from /dev/zero, the kernel zero-fills our buffer. */
	for (t = now(); now() - t < 0.5;)
		if (read(fd, buf, sizeof(buf)) != sizeof(buf))
			return 1;
	report("read() /dev/zero", &prev);

	/* Phase 3: sleep 20 times; each sleep gives the CPU away voluntarily. */
	for (int i = 0; i < 20; i++)
		usleep(10000);
	report("usleep() x 20", &prev);
	// ANCHOR_END: phases
	return 0;
}
