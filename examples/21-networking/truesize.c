// truesize: how much receive buffer one datagram really costs.
// A UDP socket on 127.0.0.1 sends datagrams to itself without reading them.
// SO_MEMINFO shows sk_rmem_alloc (sum of skb->truesize of queued skbs) and
// sk_drops, so we can see the per-skb overhead and when the queue overflows.
#include <arpa/inet.h>
#include <linux/sock_diag.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#ifndef SO_MEMINFO
#define SO_MEMINFO 55
#endif

static void die(const char *what)
{
	perror(what);
	exit(1);
}

static void meminfo(int fd, unsigned int *rmem, unsigned int *rcvbuf,
		    unsigned int *drops)
{
	unsigned int mi[SK_MEMINFO_VARS];
	socklen_t len = sizeof(mi);

	if (getsockopt(fd, SOL_SOCKET, SO_MEMINFO, mi, &len) < 0)
		die("SO_MEMINFO");
	*rmem = mi[SK_MEMINFO_RMEM_ALLOC];
	*rcvbuf = mi[SK_MEMINFO_RCVBUF];
	*drops = mi[SK_MEMINFO_DROPS];
}

// Open a fresh socket bound to 127.0.0.1 and connected to itself.
static int self_socket(void)
{
	struct sockaddr_in a = { .sin_family = AF_INET };
	socklen_t alen = sizeof(a);
	int fd = socket(AF_INET, SOCK_DGRAM, 0);

	if (fd < 0)
		die("socket");
	a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	if (bind(fd, (struct sockaddr *)&a, sizeof(a)) < 0)
		die("bind");
	getsockname(fd, (struct sockaddr *)&a, &alen);
	if (connect(fd, (struct sockaddr *)&a, sizeof(a)) < 0)
		die("connect");
	return fd;
}

// ANCHOR: main
int main(void)
{
	static char buf[65536];
	static const int sizes[] = { 1, 100, 1000, 1472, 4000, 16000 };
	unsigned int rmem, rcvbuf, drops;
	unsigned int i;

	printf("%8s %10s %10s\n", "payload", "truesize", "overhead");
	for (i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
		int fd = self_socket();

		if (send(fd, buf, sizes[i], 0) < 0)
			die("send");
		meminfo(fd, &rmem, &rcvbuf, &drops);
		printf("%8d %10u %10d\n", sizes[i], rmem, (int)rmem - sizes[i]);
		close(fd);
	}

	// Flood one socket with 1-byte datagrams until it starts dropping.
	int fd = self_socket();
	int sent = 0;

	meminfo(fd, &rmem, &rcvbuf, &drops);
	printf("\nsk_rcvbuf=%u\n", rcvbuf);
	for (sent = 0; sent < 2000; sent++)
		if (send(fd, buf, 1, 0) < 0)
			die("send");
	meminfo(fd, &rmem, &rcvbuf, &drops);
	printf("sent %d one-byte datagrams: queued %d (%u bytes of rmem), "
	       "dropped %u\n", sent, sent - (int)drops, rmem, drops);
	close(fd);
	return 0;
}
// ANCHOR_END: main
