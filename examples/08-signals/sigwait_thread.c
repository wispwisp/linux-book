// sigwait_thread: a dedicated thread receives all process signals synchronously.
#define _GNU_SOURCE
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <dirent.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

static sigset_t handled;
static volatile int stop;

static void *worker(void *arg)
{
	(void)arg;
	while (!stop)
		usleep(1000);      /* "useful work"; signals never interrupt it */
	return NULL;
}

static void *signal_thread(void *arg)
{
	siginfo_t si;

	(void)arg;
	printf("signal thread tid=%d waits in sigwaitinfo()\n", gettid());
	for (;;) {
		int sig = sigwaitinfo(&handled, &si);

		printf("tid=%d got %s from pid %d (si_code=%d)\n",
		       gettid(), sigabbrev_np(sig), si.si_pid, si.si_code);
		if (sig == SIGTERM) {
			stop = 1;
			return NULL;
		}
	}
}

/* Print SigBlk of every thread of the process. */
static void show_masks(void)
{
	DIR *d = opendir("/proc/self/task");
	struct dirent *e;

	while ((e = readdir(d))) {
		char path[300], line[128];
		FILE *f;

		if (e->d_name[0] == '.')
			continue;
		snprintf(path, sizeof(path), "/proc/self/task/%s/status", e->d_name);
		f = fopen(path, "r");
		while (f && fgets(line, sizeof(line), f))
			if (!strncmp(line, "SigBlk", 6))
				printf("  tid %s %s", e->d_name, line);
		if (f)
			fclose(f);
	}
	closedir(d);
}

int main(void)
{
	pthread_t w[2], st;

	setvbuf(stdout, NULL, _IOLBF, 0);
	sigemptyset(&handled);
	sigaddset(&handled, SIGUSR1);
	sigaddset(&handled, SIGHUP);
	sigaddset(&handled, SIGTERM);
	/* Block before creating threads: every new thread inherits this mask. */
	pthread_sigmask(SIG_BLOCK, &handled, NULL);

	for (int i = 0; i < 2; i++)
		pthread_create(&w[i], NULL, worker, NULL);
	pthread_create(&st, NULL, signal_thread, NULL);
	usleep(50000);
	printf("main tid=%d, masks of all threads:\n", gettid());
	show_masks();

	kill(getpid(), SIGUSR1);   /* to the process: lands in shared_pending */
	kill(getpid(), SIGHUP);
	usleep(50000);
	kill(getpid(), SIGTERM);

	pthread_join(st, NULL);
	for (int i = 0; i < 2; i++)
		pthread_join(w[i], NULL);
	printf("all threads finished\n");
	return 0;
}
