// backlog: what the listen() backlog limits.
// Usage: backlog [backlog] [clients] [wait-ms]
// A listener on 127.0.0.1 with backlog B never calls accept(). Clients
// connect in non-blocking mode; we then look at each client's TCP state
// and at the listener's accept queue through TCP_INFO.
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/tcp.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static void die(const char *what)
{
	perror(what);
	exit(1);
}

// Kernel TCP states, in the order of enum in include/net/tcp_states.h.
static const char *const state_name[] = {
	"?",	     "ESTABLISHED", "SYN_SENT",	  "SYN_RECV",
	"FIN_WAIT1", "FIN_WAIT2",   "TIME_WAIT",  "CLOSE",
	"CLOSE_WAIT", "LAST_ACK",   "LISTEN",	  "CLOSING",
};

static void tcp_info(int fd, struct tcp_info *ti)
{
	socklen_t len = sizeof(*ti);

	memset(ti, 0, sizeof(*ti));
	if (getsockopt(fd, IPPROTO_TCP, TCP_INFO, ti, &len) < 0)
		die("TCP_INFO");
}

// ANCHOR: main
int main(int argc, char **argv)
{
	int backlog = argc > 1 ? atoi(argv[1]) : 3;
	int nclients = argc > 2 ? atoi(argv[2]) : 8;
	int wait_ms = argc > 3 ? atoi(argv[3]) : 200;
	struct sockaddr_in a = { .sin_family = AF_INET };
	socklen_t alen = sizeof(a);
	struct tcp_info ti;
	int lfd, i, *cfd;

	lfd = socket(AF_INET, SOCK_STREAM, 0);
	if (lfd < 0)
		die("socket");
	a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	if (bind(lfd, (struct sockaddr *)&a, sizeof(a)) < 0)
		die("bind");
	if (listen(lfd, backlog) < 0)
		die("listen");
	getsockname(lfd, (struct sockaddr *)&a, &alen);

	cfd = calloc(nclients, sizeof(*cfd));
	for (i = 0; i < nclients; i++) {
		cfd[i] = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
		if (cfd[i] < 0)
			die("socket");
		if (connect(cfd[i], (struct sockaddr *)&a, sizeof(a)) < 0 &&
		    errno != EINPROGRESS)
			die("connect");
		// Let the loopback handshake finish before the next client.
		usleep(20000);
	}
	usleep(wait_ms * 1000);

	// For a listener, tcp_get_info() reuses two fields:
	// tcpi_unacked = sk_ack_backlog, tcpi_sacked = sk_max_ack_backlog.
	tcp_info(lfd, &ti);
	printf("listen(fd, %d): accept queue %u of max %u\n", backlog,
	       ti.tcpi_unacked, ti.tcpi_sacked);

	for (i = 0; i < nclients; i++) {
		tcp_info(cfd[i], &ti);
		printf("client %d: %-11s retransmits=%u\n", i,
		       state_name[ti.tcpi_state], ti.tcpi_total_retrans);
	}
	return 0;
}
// ANCHOR_END: main
