// eintr: a signal interrupts a blocking read(); SA_RESTART decides what happens.
// Usage: eintr [norestart|restart|signal]
#define _GNU_SOURCE
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t got;

static void on_alarm(int sig) { (void)sig; got++; }

static double now(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

int main(int argc, char **argv)
{
	const char *mode = argc > 1 ? argv[1] : "norestart";
	struct sigaction sa = { .sa_handler = on_alarm };
	char buf[64];
	int fd[2];

	if (!strcmp(mode, "signal"))
		signal(SIGALRM, on_alarm);   /* glibc signal(): BSD semantics */
	else {
		if (!strcmp(mode, "restart"))
			sa.sa_flags = SA_RESTART;
		sigaction(SIGALRM, &sa, NULL);
	}
	struct sigaction cur;

	sigaction(SIGALRM, NULL, &cur);
	printf("mode %s: SA_RESTART is %s\n", mode,
	       cur.sa_flags & SA_RESTART ? "set" : "not set");

	if (pipe(fd) < 0)
		return 1;
	if (fork() == 0) {             /* writer: data arrives after 2 s */
		close(fd[0]);
		sleep(2);
		if (write(fd[1], "data", 4) != 4)
			_exit(1);
		_exit(0);
	}
	close(fd[1]);

	alarm(1);                      /* the signal arrives after 1 s */
	double t0 = now();
	ssize_t n = read(fd[0], buf, sizeof(buf));
	int err = errno;
	double t = now() - t0;

	if (n < 0)
		printf("read: -1, errno=%s after %.1f s, handler ran %d time(s)\n",
		       strerrorname_np(err), t, (int)got);
	else
		printf("read: %zd bytes after %.1f s, handler ran %d time(s)\n", n, t, (int)got);
	return 0;
}
