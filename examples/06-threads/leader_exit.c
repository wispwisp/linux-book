// The main thread (the thread group leader) exits with pthread_exit():
// the process keeps running, and the leader stays a zombie until the last thread is gone.
#define _GNU_SOURCE
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static pid_t pid;

// Print the lines of a /proc status file that start with one of the keys.
static void show(const char *path, const char *k1, const char *k2)
{
	char line[256];
	FILE *f = fopen(path, "r");
	if (!f)
		return;
	while (fgets(line, sizeof(line), f))
		if (strncmp(line, k1, strlen(k1)) == 0 || (k2 && strncmp(line, k2, strlen(k2)) == 0))
			printf("  %s: %s", path, line);
	fclose(f);
}

static void *worker(void *arg)
{
	(void)arg;
	char path[64];
	sleep(1);                          // let the leader finish pthread_exit()
	printf("worker tid=%d, getpid()=%d\n", gettid(), getpid());
	snprintf(path, sizeof(path), "/proc/%d/status", pid);
	show(path, "State:", "Threads:");
	snprintf(path, sizeof(path), "/proc/%d/task/%d/status", pid, gettid());
	show(path, "State:", NULL);
	fflush(stdout);
	return NULL;                       // last thread: the whole process exits with 0
}

int main(void)
{
	pthread_t t;
	pid = getpid();
	if (pthread_create(&t, NULL, worker, NULL) != 0)
		return 1;
	printf("main: tid=%d calls pthread_exit()\n", gettid());
	fflush(stdout);
	pthread_exit(NULL);                // not exit(): only the leader task ends
}
