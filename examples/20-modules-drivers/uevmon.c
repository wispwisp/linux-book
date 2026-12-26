// uevmon: receive kernel uevents directly from the NETLINK_KOBJECT_UEVENT
// socket, the same messages udevd reads. Each message is a sequence of
// NUL-terminated strings: "ACTION@DEVPATH", then KEY=VALUE pairs.
#include <linux/netlink.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

int main(int argc, char **argv)
{
	int count = argc > 1 ? atoi(argv[1]) : -1;	/* messages to print */
	struct sockaddr_nl addr = {
		.nl_family = AF_NETLINK,
		.nl_groups = 1,		/* group 1: events sent by the kernel */
	};
	char buf[8192];
	int fd;

	// ANCHOR: socket
	fd = socket(AF_NETLINK, SOCK_DGRAM | SOCK_CLOEXEC, NETLINK_KOBJECT_UEVENT);
	if (fd < 0 || bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
		perror("netlink");
		return 1;
	}
	// ANCHOR_END: socket
	while (count != 0) {
		ssize_t n = recv(fd, buf, sizeof(buf) - 1, 0);

		if (n <= 0)
			break;
		buf[n] = '\0';
		// Walk the NUL-separated strings of one message.
		for (char *p = buf; p < buf + n; p += strlen(p) + 1)
			printf("%s%s\n", p == buf ? "" : "  ", p);
		fflush(stdout);
		if (count > 0)
			count--;
	}
	close(fd);
	return 0;
}
