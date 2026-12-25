/*
 * pollfile: a regular file has no ->poll method; poll() reports it as
 * always ready, epoll refuses to watch it.
 * Usage: pollfile FILE
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <poll.h>
#include <sys/epoll.h>

int main(int argc, char **argv)
{
	struct pollfd pfd[2];
	struct epoll_event ev = { .events = EPOLLIN };
	int p[2], epfd, n;

	if (argc != 2 || pipe(p) < 0)
		return 2;
	pfd[0].fd = open(argv[1], O_RDONLY);
	if (pfd[0].fd < 0) {
		perror(argv[1]);
		return 1;
	}
	pfd[0].events = pfd[1].events = POLLIN | POLLOUT;
	pfd[1].fd = p[0];	/* empty pipe, read end */

	n = poll(pfd, 2, 1000);
	printf("poll() = %d: file revents 0x%x, empty pipe revents 0x%x\n",
	       n, pfd[0].revents, pfd[1].revents);

	epfd = epoll_create1(0);
	if (epoll_ctl(epfd, EPOLL_CTL_ADD, pfd[0].fd, &ev) < 0)
		printf("epoll_ctl(ADD, file) = -1 %s\n", strerrorname_np(errno));
	if (epoll_ctl(epfd, EPOLL_CTL_ADD, p[0], &ev) == 0)
		printf("epoll_ctl(ADD, pipe) = 0\n");
	return 0;
}
