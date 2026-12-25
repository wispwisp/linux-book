// execve() from a non-leader thread: the kernel kills the other threads
// and the caller takes over the leader's PID (de_thread()).
#define _GNU_SOURCE
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static __attribute__((noreturn)) void *idle(void *arg)
{
	(void)arg;
	for (;;)
		pause();
}

static void *worker(void *arg)
{
	(void)arg;
	char tid[16];
	snprintf(tid, sizeof(tid), "%d", gettid());
	printf("before: worker getpid()=%d gettid()=%d calls execve()\n", getpid(), gettid());
	fflush(stdout);
	char *argv[] = { "exec_thread", "after", tid, NULL };
	execv("/proc/self/exe", argv);
	perror("execv");
	return NULL;
}

int main(int argc, char **argv)
{
	if (argc == 3 && strcmp(argv[1], "after") == 0) {
		printf("after:  getpid()=%d gettid()=%d (was tid %s)\n", getpid(), gettid(), argv[2]);
		FILE *f = fopen("/proc/self/status", "r");
		char line[256];
		while (f && fgets(line, sizeof(line), f))
			if (strncmp(line, "Threads:", 8) == 0)
				printf("after:  %s", line);
		return 0;
	}
	pthread_t t[3];
	printf("before: main   getpid()=%d gettid()=%d, starting 3 threads\n", getpid(), gettid());
	for (int i = 1; i < 3; i++)                  // two idle threads
		pthread_create(&t[i], NULL, idle, NULL);
	sleep(1);
	pthread_create(&t[0], NULL, worker, NULL);  // this one calls execve()
	pause();                                     // killed by de_thread()
	return 1;
}
