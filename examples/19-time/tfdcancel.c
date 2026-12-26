// tfdcancel: arm a CLOCK_REALTIME timerfd far in the future with
// TFD_TIMER_CANCEL_ON_SET and wait. If somebody sets the system clock
// meanwhile, read() fails with ECANCELED.
//
//   tfdcancel [WAIT_SECONDS]
#include <errno.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/timerfd.h>
#include <time.h>
#include <unistd.h>

int main(int argc, char **argv)
{
	int wait_s = argc > 1 ? atoi(argv[1]) : 60;
	struct timespec now;
	int fd = timerfd_create(CLOCK_REALTIME, TFD_CLOEXEC);

	// ANCHOR: arm
	clock_gettime(CLOCK_REALTIME, &now);
	struct itimerspec its = { .it_value = { now.tv_sec + 3600, 0 } };	// in one hour

	if (fd < 0 || timerfd_settime(fd, TFD_TIMER_ABSTIME | TFD_TIMER_CANCEL_ON_SET, &its, NULL)) {
		perror("timerfd");
		return 1;
	}
	// ANCHOR_END: arm
	printf("armed for %ld (now %ld), waiting up to %d s\n",
	       (long)its.it_value.tv_sec, (long)now.tv_sec, wait_s);
	fflush(stdout);

	// ANCHOR: wait
	struct pollfd p = { .fd = fd, .events = POLLIN };
	int r = poll(&p, 1, wait_s * 1000);
	if (r == 0) {
		printf("no clock change\n");
		return 0;
	}
	uint64_t ticks;
	if (read(fd, &ticks, sizeof(ticks)) < 0 && errno == ECANCELED) {
		clock_gettime(CLOCK_REALTIME, &now);
		printf("read: %s: the clock was set, now %ld\n", strerror(errno), (long)now.tv_sec);
		return 0;
	}
	printf("timer expired %llu time(s)\n", (unsigned long long)ticks);
	// ANCHOR_END: wait
	return 0;
}
