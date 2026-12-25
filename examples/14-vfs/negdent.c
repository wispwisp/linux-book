// negdent.c: every failed lookup leaves a negative dentry in the dcache.
// Looks up N names that do not exist and shows /proc/sys/fs/dentry-state.
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

// dentry-state: nr_dentry nr_unused age_limit want_pages nr_negative dummy
static void dentry_state(long *total, long *unused, long *negative)
{
	FILE *f = fopen("/proc/sys/fs/dentry-state", "r");
	long age, want;

	if (!f || fscanf(f, "%ld %ld %ld %ld %ld", total, unused, &age, &want,
			 negative) != 5) {
		perror("dentry-state");
		exit(1);
	}
	fclose(f);
}

static double now(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

// ANCHOR: main
int main(int argc, char **argv)
{
	int n = argc > 1 ? atoi(argv[1]) : 100000;
	long t0, u0, n0, t1, u1, n1;
	char name[64];
	struct stat st;
	double start, first, second;
	int i;

	dentry_state(&t0, &u0, &n0);

	// First pass: the names are not in the dcache, the file system is asked.
	start = now();
	for (i = 0; i < n; i++) {
		snprintf(name, sizeof(name), "no-such-file-%d-%d", getpid(), i);
		stat(name, &st);
	}
	first = now() - start;
	dentry_state(&t1, &u1, &n1);

	// Second pass: the same names, now answered by negative dentries.
	start = now();
	for (i = 0; i < n; i++) {
		snprintf(name, sizeof(name), "no-such-file-%d-%d", getpid(), i);
		stat(name, &st);
	}
	second = now() - start;

	printf("lookups of missing names: %d\n", n);
	printf("nr_dentry   %8ld -> %8ld  (%+ld)\n", t0, t1, t1 - t0);
	printf("nr_unused   %8ld -> %8ld  (%+ld)\n", u0, u1, u1 - u0);
	printf("nr_negative %8ld -> %8ld  (%+ld)\n", n0, n1, n1 - n0);
	printf("first pass  %.0f ns per stat()\n", first / n * 1e9);
	printf("second pass %.0f ns per stat()\n", second / n * 1e9);
	return 0;
}
// ANCHOR_END: main
