// membufctl: user-space side of the membuf ioctl interface.
//   membufctl stats DEV       print the counters of the device
//   membufctl clear DEV       drop the contents
//   membufctl limit DEV N     set the write limit to N bytes
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include "membuf_ioctl.h"

static void usage(void)
{
	fprintf(stderr, "usage: membufctl stats|clear DEV | limit DEV N\n");
	exit(2);
}

int main(int argc, char **argv)
{
	int fd, ret;

	if (argc < 3)
		usage();
	fd = open(argv[2], O_RDONLY);
	if (fd < 0) {
		perror(argv[2]);
		return 1;
	}
	// ANCHOR: calls
	if (strcmp(argv[1], "stats") == 0) {
		struct membuf_stats st;

		ret = ioctl(fd, MEMBUF_IOC_GET_STATS, &st);
		if (ret == 0)
			printf("opens %llu reads %llu writes %llu "
			       "bytes_read %llu bytes_written %llu used %u limit %u\n",
			       (unsigned long long)st.opens, (unsigned long long)st.reads,
			       (unsigned long long)st.writes,
			       (unsigned long long)st.bytes_read,
			       (unsigned long long)st.bytes_written, st.used, st.limit);
	} else if (strcmp(argv[1], "clear") == 0) {
		ret = ioctl(fd, MEMBUF_IOC_CLEAR);
	} else if (strcmp(argv[1], "limit") == 0 && argc == 4) {
		__u32 limit = strtoul(argv[3], NULL, 0);

		ret = ioctl(fd, MEMBUF_IOC_SET_LIMIT, &limit);
	} else {
		usage();
	}
	// ANCHOR_END: calls
	if (ret < 0) {
		fprintf(stderr, "ioctl on %s: %s (errno %d)\n", argv[2],
			strerror(errno), errno);
		return 1;
	}
	return 0;
}
