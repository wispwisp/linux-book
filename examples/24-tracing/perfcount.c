/*
 * perfcount.c - count hardware and software events of our own process
 * with perf_event_open(2), the way "perf stat" does it.
 *
 * First we fill a 64 MiB array (every new page is a page fault), then sum
 * it sequentially and in a random order. The random walk misses the caches
 * and needs many more cycles per instruction.
 *
 * Exit code 77 means "perf_event_open is not permitted here" or "there is
 * no hardware PMU" (e.g. in a virtual machine).
 */
#define _GNU_SOURCE
#include <errno.h>
#include <linux/perf_event.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <unistd.h>

#define N (16 * 1024 * 1024)	/* 16M ints = 64 MiB */

// ANCHOR: open
static int perf_open(uint32_t type, uint64_t config, int group_fd)
{
	struct perf_event_attr attr;

	memset(&attr, 0, sizeof(attr));
	attr.size = sizeof(attr);
	attr.type = type;
	attr.config = config;
	attr.disabled = (group_fd == -1);	/* only the leader starts disabled */
	attr.exclude_kernel = 1;		/* count user mode only */
	attr.exclude_hv = 1;
	attr.read_format = PERF_FORMAT_GROUP |
			   PERF_FORMAT_TOTAL_TIME_ENABLED |
			   PERF_FORMAT_TOTAL_TIME_RUNNING;
	/* pid = 0, cpu = -1: this process, on any CPU. No glibc wrapper. */
	return syscall(SYS_perf_event_open, &attr, 0, -1, group_fd, 0);
}
// ANCHOR_END: open

static const char *names[] = { "cycles", "instructions", "cache-misses",
			       "task-clock (ns)", "page-faults" };

struct group_read {
	uint64_t nr, time_enabled, time_running;
	uint64_t values[3];	/* no PERF_FORMAT_ID: just the counts */
};

static int *a;
static uint32_t *order;

static long fill(void)
{
	for (int i = 0; i < N; i++)
		a[i] = i;	/* the first write to each page faults it in */
	return 0;
}

static long seq_sum(void)
{
	long s = 0;

	for (int i = 0; i < N; i++)
		s += a[i];
	return s;
}

static long rnd_sum(void)
{
	long s = 0;

	for (int i = 0; i < N; i++)
		s += a[order[i]];
	return s;
}

// ANCHOR: measure
static void measure(const char *what, long (*fn)(void), int hw, int sw)
{
	struct group_read h, s;
	long r;

	ioctl(hw, PERF_EVENT_IOC_RESET, PERF_IOC_FLAG_GROUP);
	ioctl(sw, PERF_EVENT_IOC_RESET, PERF_IOC_FLAG_GROUP);
	ioctl(hw, PERF_EVENT_IOC_ENABLE, PERF_IOC_FLAG_GROUP);
	ioctl(sw, PERF_EVENT_IOC_ENABLE, PERF_IOC_FLAG_GROUP);
	r = fn();
	ioctl(hw, PERF_EVENT_IOC_DISABLE, PERF_IOC_FLAG_GROUP);
	ioctl(sw, PERF_EVENT_IOC_DISABLE, PERF_IOC_FLAG_GROUP);

	if (read(hw, &h, sizeof(h)) < 0 || read(sw, &s, sizeof(s)) < 0) {
		perror("read");
		exit(1);
	}
	printf("%s (result %ld):\n", what, r);
	for (uint64_t i = 0; i < h.nr; i++)
		printf("  %16llu  %s\n", (unsigned long long)h.values[i], names[i]);
	for (uint64_t i = 0; i < s.nr; i++)
		printf("  %16llu  %s\n", (unsigned long long)s.values[i], names[3 + i]);
	printf("  IPC %.2f, hw group ran %.0f%% of the time\n",
	       (double)h.values[1] / h.values[0],
	       100.0 * h.time_running / h.time_enabled);
}
// ANCHOR_END: measure

int main(void)
{
	int hw, sw;

	/* Group 1: hardware counters, scheduled onto the PMU together. */
	hw = perf_open(PERF_TYPE_HARDWARE, PERF_COUNT_HW_CPU_CYCLES, -1);
	if (hw < 0) {
		int e = errno;

		fprintf(stderr, "perf_event_open: %s\n", strerror(e));
		/* EACCES/EPERM: not allowed; ENOENT/EOPNOTSUPP: no hardware PMU (VM) */
		return (e == EACCES || e == EPERM || e == ENOENT || e == EOPNOTSUPP) ? 77 : 1;
	}
	if (perf_open(PERF_TYPE_HARDWARE, PERF_COUNT_HW_INSTRUCTIONS, hw) < 0 ||
	    perf_open(PERF_TYPE_HARDWARE, PERF_COUNT_HW_CACHE_MISSES, hw) < 0) {
		perror("perf_event_open (hw group)");
		return 1;
	}
	/* Group 2: software events, counted by the kernel itself. */
	sw = perf_open(PERF_TYPE_SOFTWARE, PERF_COUNT_SW_TASK_CLOCK, -1);
	if (sw < 0 || perf_open(PERF_TYPE_SOFTWARE, PERF_COUNT_SW_PAGE_FAULTS, sw) < 0) {
		perror("perf_event_open (sw group)");
		return 1;
	}

	a = malloc(N * sizeof(*a));
	order = malloc(N * sizeof(*order));
	if (!a || !order)
		return 1;
	measure("fill (first touch)", fill, hw, sw);
	for (uint32_t i = 0; i < N; i++)
		order[i] = i;
	for (uint32_t i = N - 1; i > 0; i--) {	/* Fisher-Yates shuffle */
		uint32_t j = ((uint64_t)rand() * (i + 1)) / ((uint64_t)RAND_MAX + 1);
		uint32_t t = order[i];

		order[i] = order[j];
		order[j] = t;
	}
	measure("sequential", seq_sum, hw, sw);
	measure("random", rnd_sum, hw, sw);
	return 0;
}
