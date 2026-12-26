// tfd: a periodic timerfd watched with epoll. Each read() returns the
// number of expirations since the previous read, so a stalled consumer
// sees a count larger than one instead of a queue of events.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/epoll.h>
#include <sys/timerfd.h>
#include <unistd.h>

static void show_fdinfo(int fd)
{
	char path[64], line[256];
	FILE *f;

	snprintf(path, sizeof(path), "/proc/self/fdinfo/%d", fd);
	f = fopen(path, "r");
	while (f && fgets(line, sizeof(line), f))
		printf("    %s", line);
	if (f)
		fclose(f);
}

int main(void)
{
	// ANCHOR: create
	int tfd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
	struct itimerspec its = {
		.it_value = { 0, 1000000 },	// first expiry in 1 ms
		.it_interval = { 0, 1000000 },	// then every 1 ms
	};
	int ep = epoll_create1(EPOLL_CLOEXEC);
	struct epoll_event ev = { .events = EPOLLIN, .data.fd = tfd };

	if (tfd < 0 || ep < 0 || timerfd_settime(tfd, 0, &its, NULL) ||
	    epoll_ctl(ep, EPOLL_CTL_ADD, tfd, &ev)) {
		perror("setup");
		return 1;
	}
	// ANCHOR_END: create
	printf("/proc/self/fdinfo/%d:\n", tfd);
	show_fdinfo(tfd);

	// ANCHOR: loop
	uint64_t total = 0;
	for (int i = 1; i <= 6; i++) {
		uint64_t ticks;

		if (i == 4)
			usleep(10000);	// stall: the timer keeps counting
		if (epoll_wait(ep, &ev, 1, -1) != 1)
			return 1;
		if (read(tfd, &ticks, sizeof(ticks)) != sizeof(ticks))
			return 1;
		total += ticks;
		printf("wakeup %d: read %llu expiration(s), total %llu\n", i,
		       (unsigned long long)ticks, (unsigned long long)total);
	}
	// ANCHOR_END: loop

	// Nothing has expired right after a read: a non-blocking read fails.
	uint64_t ticks;
	if (read(tfd, &ticks, sizeof(ticks)) < 0)
		perror("immediate read");
	close(ep);
	close(tfd);
	return 0;
}
