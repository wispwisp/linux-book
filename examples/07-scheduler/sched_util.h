/* Small helpers shared by the chapter 07 examples. */
#ifndef SCHED_UTIL_H
#define SCHED_UTIL_H

#define _GNU_SOURCE
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define die(msg) do { perror(msg); exit(1); } while (0)

/* Monotonic time in nanoseconds. */
static inline long long now_ns(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

/* Restrict the calling thread to a single CPU. */
static inline void pin_to_cpu(int cpu)
{
	cpu_set_t set;

	CPU_ZERO(&set);
	CPU_SET(cpu, &set);
	if (sched_setaffinity(0, sizeof(set), &set))
		die("sched_setaffinity");
}

/*
 * /proc/<pid>/schedstat: time on CPU (ns), time waiting in the runqueue (ns),
 * number of times the task was picked to run.
 */
static inline int read_schedstat(pid_t pid, long long *run, long long *wait,
				 long long *slices)
{
	char path[64];
	FILE *f;
	int n;

	snprintf(path, sizeof(path), "/proc/%d/schedstat", (int)pid);
	f = fopen(path, "r");
	if (!f)
		return -1;
	n = fscanf(f, "%lld %lld %lld", run, wait, slices);
	fclose(f);
	return n == 3 ? 0 : -1;
}

/* Read one "name: value" line of /proc/<pid>/status as a number. */
static inline long long status_field(pid_t pid, const char *name)
{
	char path[64], line[256];
	size_t len = strlen(name);
	long long val = -1;
	FILE *f;

	snprintf(path, sizeof(path), "/proc/%d/status", (int)pid);
	f = fopen(path, "r");
	if (!f)
		return -1;
	while (fgets(line, sizeof(line), f))
		if (!strncmp(line, name, len) && line[len] == ':') {
			val = atoll(line + len + 1);
			break;
		}
	fclose(f);
	return val;
}

/* Burn CPU in user space until the deadline (monotonic ns). */
static inline void spin_until(long long deadline)
{
	while (now_ns() < deadline)
		;
}

#endif
