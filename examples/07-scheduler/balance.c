/*
 * Start N CPU-bound processes without any affinity and let the load
 * balancer spread them. After T seconds print, for every process, the CPU
 * time it got, its migration count and the CPU it ended on.
 *
 * usage: balance [-t seconds] N
 */
#include "sched_util.h"
#include <signal.h>
#include <sys/wait.h>

static long long sched_field(pid_t pid, const char *name)
{
	char path[64], line[256];
	size_t len = strlen(name);
	long long v = -1;
	FILE *f;

	snprintf(path, sizeof(path), "/proc/%d/sched", (int)pid);
	f = fopen(path, "r");
	if (!f)
		return -1;
	while (fgets(line, sizeof(line), f))
		if (!strncmp(line, name, len) && line[len] == ' ')
			v = atoll(strchr(line, ':') + 1);
	fclose(f);
	return v;
}

/* Field 39 of /proc/<pid>/stat: the CPU the task last ran on. */
static int last_cpu(pid_t pid)
{
	char path[64], buf[1024], *p;
	FILE *f;
	int cpu = -1;

	snprintf(path, sizeof(path), "/proc/%d/stat", (int)pid);
	f = fopen(path, "r");
	if (!f || !fgets(buf, sizeof(buf), f))
		return -1;
	fclose(f);
	p = strrchr(buf, ')') + 2;
	for (int field = 3; field < 39; field++)
		p = strchr(p, ' ') + 1;
	sscanf(p, "%d", &cpu);
	return cpu;
}

int main(int argc, char **argv)
{
	int secs = 5, n, opt;

	while ((opt = getopt(argc, argv, "t:")) != -1) {
		if (opt == 't')
			secs = atoi(optarg);
		else
			return 2;
	}
	if (optind >= argc) {
		fprintf(stderr, "usage: %s [-t sec] N\n", argv[0]);
		return 2;
	}
	n = atoi(argv[optind]);

	pid_t *pid = calloc(n, sizeof(*pid));
	long long *run = calloc(n, sizeof(*run)), wait, cnt;

	for (int i = 0; i < n; i++) {
		pid[i] = fork();
		if (pid[i] < 0)
			die("fork");
		if (pid[i] == 0)
			for (;;)
				;
	}
	sleep(secs);
	printf("%d processes on %ld CPUs, %d s\n", n, sysconf(_SC_NPROCESSORS_ONLN), secs);
	printf("%-8s %8s %8s %11s %9s\n", "pid", "cpu_ms", "share", "migrations", "last_cpu");
	for (int i = 0; i < n; i++) {
		read_schedstat(pid[i], &run[i], &wait, &cnt);
		printf("%-8d %8lld %7.1f%% %11lld %9d\n", pid[i], run[i] / 1000000,
		       100.0 * run[i] / (secs * 1e9),
		       sched_field(pid[i], "se.nr_migrations"), last_cpu(pid[i]));
	}
	for (int i = 0; i < n; i++) {
		kill(pid[i], SIGKILL);
		waitpid(pid[i], NULL, 0);
	}
	return 0;
}
