/*
 * epollclose: epoll watches the open file, not the descriptor number.
 * Closing a descriptor while a dup() of it is open leaves the item
 * in the interest list, where it can no longer be removed.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/epoll.h>

static void fdinfo(int epfd)
{
	char path[64], line[256];
	FILE *f;

	snprintf(path, sizeof(path), "/proc/self/fdinfo/%d", epfd);
	f = fopen(path, "r");
	while (f && fgets(line, sizeof(line), f))
		if (strncmp(line, "tfd:", 4) == 0)
			printf("  fdinfo: %s", line);
	if (f)
		fclose(f);
}

int main(void)
{
	struct epoll_event ev = { .events = EPOLLIN }, out;
	int p[2], epfd, copy, n;

	if (pipe(p) < 0)
		return 1;
	epfd = epoll_create1(EPOLL_CLOEXEC);
	ev.data.fd = p[0];
	epoll_ctl(epfd, EPOLL_CTL_ADD, p[0], &ev);
	printf("watching fd %d (epoll fd %d)\n", p[0], epfd);
	fdinfo(epfd);

	// ANCHOR: trap
	copy = dup(p[0]);	/* second reference to the same struct file */
	close(p[0]);		/* the file stays open: epoll keeps the item */
	if (write(p[1], "x", 1) != 1)
		return 1;
	n = epoll_wait(epfd, &out, 1, 0);
	printf("after close(%d): epoll_wait = %d, data.fd = %d\n", p[0], n, out.data.fd);
	if (epoll_ctl(epfd, EPOLL_CTL_DEL, p[0], NULL) < 0)
		printf("EPOLL_CTL_DEL fd %d: %s\n", p[0], strerrorname_np(errno));
	if (epoll_ctl(epfd, EPOLL_CTL_DEL, copy, NULL) < 0)
		printf("EPOLL_CTL_DEL fd %d: %s\n", copy, strerrorname_np(errno));
	fdinfo(epfd);
	close(copy);		/* last reference: __fput() removes the item */
	n = epoll_wait(epfd, &out, 1, 0);
	printf("after close(%d): epoll_wait = %d\n", copy, n);
	fdinfo(epfd);
	// ANCHOR_END: trap
	return 0;
}
