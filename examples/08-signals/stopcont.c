// stopcont: nanosleep() interrupted by SIGSTOP/SIGCONT is restarted through
// restart_syscall with the *remaining* time; a handler makes it fail with EINTR.
// Usage: stopcont [handler]
#define _GNU_SOURCE
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static void on_cont(int sig) { (void)sig; }

static double now(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

int main(int argc, char **argv)
{
	int with_handler = argc > 1 && !strcmp(argv[1], "handler");
	pid_t pid = fork();

	if (pid == 0) {
		struct timespec req = { 1, 0 }, rem = { 0, 0 };

		if (with_handler) {
			/* SA_RESTART set, but nanosleep() is never restarted after a handler */
			struct sigaction sa = { .sa_handler = on_cont, .sa_flags = SA_RESTART };
			sigaction(SIGCONT, &sa, NULL);
		}
		double t0 = now();
		int rc = nanosleep(&req, &rem);
		int err = errno;

		if (rc == 0)
			printf("nanosleep(1 s) = 0 after %.2f s\n", now() - t0);
		else
			printf("nanosleep(1 s) = -1, errno=%s after %.2f s, rem=%ld.%02ld s\n",
			       strerrorname_np(err), now() - t0,
			       (long)rem.tv_sec, rem.tv_nsec / 10000000);
		fflush(stdout);
		_exit(0);
	}
	usleep(300000);
	kill(pid, SIGSTOP);              /* stopped for 0.3 s in the middle */
	usleep(300000);
	kill(pid, SIGCONT);
	waitpid(pid, NULL, 0);
	return 0;
}
