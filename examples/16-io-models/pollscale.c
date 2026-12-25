/*
 * pollscale: cost of one select(), poll() and epoll_wait() call when
 * N pipes are watched and exactly one of them is readable.
 * Usage: pollscale N [N...]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <poll.h>
#include <sys/epoll.h>
#include <sys/resource.h>
#include <sys/select.h>

#define ITER 2000

static double now(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

static void die(const char *what)
{
	perror(what);
	exit(1);
}

static void measure(int n)
{
	int (*p)[2] = calloc(n, sizeof(*p));
	struct pollfd *pfd = calloc(n, sizeof(*pfd));
	struct epoll_event ev, out[8];
	int i, k, maxfd = 0, epfd;
	size_t words;
	unsigned long *set, *in;
	double t0, t_sel, t_poll, t_ep;

	for (i = 0; i < n; i++) {
		if (pipe(p[i]) < 0)
			die("pipe");
		if (p[i][0] > maxfd)
			maxfd = p[i][0];
	}
	if (write(p[n - 1][1], "x", 1) != 1)	/* only the last pipe is ready */
		die("write");

	// ANCHOR: select
	/* fd_set of glibc has FD_SETSIZE (1024) bits; the kernel accepts any
	 * nfds up to the size of the fd table, so build a bigger bitmap */
	words = (maxfd + 1 + 63) / 64;
	set = calloc(words, sizeof(long));
	in = calloc(words, sizeof(long));
	for (i = 0; i < n; i++)
		set[p[i][0] / 64] |= 1UL << (p[i][0] % 64);
	t0 = now();
	for (k = 0; k < ITER; k++) {
		struct timeval tv = { 0, 0 };

		memcpy(in, set, words * sizeof(long));	/* select overwrites it */
		if (select(maxfd + 1, (fd_set *)in, NULL, NULL, &tv) != 1)
			die("select");
	}
	t_sel = (now() - t0) / ITER;
	// ANCHOR_END: select

	for (i = 0; i < n; i++) {
		pfd[i].fd = p[i][0];
		pfd[i].events = POLLIN;
	}
	t0 = now();
	for (k = 0; k < ITER; k++)
		if (poll(pfd, n, 0) != 1)
			die("poll");
	t_poll = (now() - t0) / ITER;

	// ANCHOR: epoll
	epfd = epoll_create1(0);
	for (i = 0; i < n; i++) {
		ev.events = EPOLLIN;
		ev.data.u32 = i;
		if (epoll_ctl(epfd, EPOLL_CTL_ADD, p[i][0], &ev) < 0)
			die("epoll_ctl");
	}
	t0 = now();
	for (k = 0; k < ITER; k++)
		if (epoll_wait(epfd, out, 8, 0) != 1)
			die("epoll_wait");
	t_ep = (now() - t0) / ITER;
	// ANCHOR_END: epoll

	printf("%7d %12.2f %12.2f %12.2f\n", n, t_sel * 1e6, t_poll * 1e6, t_ep * 1e6);
	close(epfd);
	for (i = 0; i < n; i++) {
		close(p[i][0]);
		close(p[i][1]);
	}
	free(p);
	free(pfd);
	free(set);
	free(in);
}

int main(int argc, char **argv)
{
	struct rlimit rl;
	int i;

	/* each pipe takes two descriptors: raise the soft limit to the hard one */
	if (getrlimit(RLIMIT_NOFILE, &rl) == 0 && rl.rlim_cur < rl.rlim_max) {
		rl.rlim_cur = rl.rlim_max;
		setrlimit(RLIMIT_NOFILE, &rl);
	}

	printf("%7s %12s %12s %12s   (microseconds per call)\n",
	       "fds", "select", "poll", "epoll_wait");
	for (i = 1; i < argc; i++)
		measure(atoi(argv[i]));
	return 0;
}
