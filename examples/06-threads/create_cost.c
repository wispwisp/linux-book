// What it costs to create and finish a thread, a process with fork(),
// and a process with vfork(). Every iteration is timed separately and the
// median is printed, so that a busy machine distorts the result less.
// Usage: create_cost [count] [MiB of touched memory]
#define _GNU_SOURCE
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static int n;                    // globals: vfork() would clobber locals
static size_t mib;
static double *samples;
static char *mem;

static double now_us(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1e6 + ts.tv_nsec / 1e3;
}

static int cmp(const void *a, const void *b)
{
	double x = *(const double *)a, y = *(const double *)b;
	return (x > y) - (x < y);
}

static double median(void)
{
	qsort(samples, n, sizeof(double), cmp);
	return samples[n / 2];
}

static void *nothing(void *arg)
{
	return arg;
}

int main(int argc, char **argv)
{
	n = argc > 1 ? atoi(argv[1]) : 1000;
	mib = argc > 2 ? (size_t)atoi(argv[2]) : 256;
	samples = calloc(n, sizeof(double));
	// 4 KiB pages only (no THP), all touched: fork() must copy one PTE per page.
	mem = mmap(NULL, mib << 20, PROT_READ | PROT_WRITE,
		   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	madvise(mem, mib << 20, MADV_NOHUGEPAGE);
	memset(mem, 1, mib << 20);

	for (int i = 0; i < n; i++) {
		pthread_t t;
		double t0 = now_us();
		pthread_create(&t, NULL, nothing, NULL);
		pthread_join(t, NULL);
		samples[i] = now_us() - t0;
	}
	double th = median();
	for (int i = 0; i < n; i++) {
		double t0 = now_us();
		pid_t p = fork();
		if (p == 0)
			_exit(0);
		waitpid(p, NULL, 0);
		samples[i] = now_us() - t0;
	}
	double fk = median();
	for (int i = 0; i < n; i++) {
		double t0 = now_us();
		pid_t p = vfork();
		if (p == 0)
			_exit(0);
		waitpid(p, NULL, 0);
		samples[i] = now_us() - t0;
	}
	double vf = median();
	printf("%zu MiB touched, median of %d runs:\n", mib, n);
	printf("  pthread_create+join: %8.1f us\n", th);
	printf("  fork+wait:           %8.1f us\n", fk);
	printf("  vfork+wait:          %8.1f us\n", vf);
	munmap(mem, mib << 20);
	return 0;
}
