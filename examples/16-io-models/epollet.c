/*
 * epollet: level-triggered vs edge-triggered vs one-shot epoll on a pipe.
 * 10 bytes are written, the reader takes 4 bytes per reported event.
 */
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/epoll.h>

static void run(const char *name, unsigned flags)
{
	struct epoll_event ev = { .events = EPOLLIN | flags }, out;
	int p[2], epfd, round;
	char buf[4];

	if (pipe(p) < 0)
		return;
	epfd = epoll_create1(0);
	epoll_ctl(epfd, EPOLL_CTL_ADD, p[0], &ev);
	if (write(p[1], "0123456789", 10) != 10)
		return;

	// ANCHOR: loop
	printf("%s:", name);
	for (round = 0; round < 4; round++) {
		int n = epoll_wait(epfd, &out, 1, 0);

		if (n == 0) {
			printf(" [no event]");
			continue;
		}
		n = read(p[0], buf, sizeof(buf));	/* take only 4 bytes */
		printf(" [event, read %d]", n);
	}
	/* new data arrives: does the stalled descriptor wake up? */
	if (write(p[1], "x", 1) != 1)
		return;
	printf(" | after write: %d event(s)\n", epoll_wait(epfd, &out, 1, 0));
	// ANCHOR_END: loop
	close(p[0]);
	close(p[1]);
	close(epfd);
}

int main(void)
{
	run("level-triggered", 0);
	run("edge-triggered ", EPOLLET);
	run("one-shot       ", EPOLLONESHOT);
	return 0;
}
