// softirqtop: how many times each softirq vector ran on each CPU.
//
//   softirqtop          - totals since boot (same as /proc/softirqs)
//   softirqtop -d MS    - runs during MS milliseconds
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define NVEC 10
#define MAX_CPU 256

static char names[NVEC][16];
static int ncpu;

// Parse /proc/softirqs: a header with CPU names, then one line per vector.
static void snapshot(unsigned long v[NVEC][MAX_CPU])
{
	FILE *f = fopen("/proc/softirqs", "r");
	char line[8192];
	int i = 0;

	if (!f) {
		perror("/proc/softirqs");
		exit(1);
	}
	if (fgets(line, sizeof(line), f)) {
		ncpu = 0;
		for (char *p = line; (p = strstr(p, "CPU")); p += 3)
			ncpu++;
	}
	while (i < NVEC && fgets(line, sizeof(line), f)) {
		char *p = strchr(line, ':');

		if (!p)
			continue;
		*p++ = '\0';
		sscanf(line, " %15s", names[i]);
		for (int c = 0; c < ncpu; c++)
			v[i][c] = strtoul(p, &p, 10);
		i++;
	}
	fclose(f);
}

static unsigned long a[NVEC][MAX_CPU], b[NVEC][MAX_CPU];

int main(int argc, char **argv)
{
	long ms = 0;

	if (argc == 3 && strcmp(argv[1], "-d") == 0)
		ms = atol(argv[2]);
	snapshot(a);
	if (ms) {
		struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L };

		nanosleep(&ts, NULL);
		snapshot(b);
	}
	printf("%9s", "");
	for (int c = 0; c < ncpu; c++)
		printf(" %6s%-3d", "CPU", c);
	printf("\n");
	for (int i = 0; i < NVEC; i++) {
		printf("%9s", names[i]);
		for (int c = 0; c < ncpu; c++)
			printf(" %9lu", ms ? b[i][c] - a[i][c] : a[i][c]);
		printf("\n");
	}
	if (ms)
		printf("(runs during %ld ms)\n", ms);
	return 0;
}
