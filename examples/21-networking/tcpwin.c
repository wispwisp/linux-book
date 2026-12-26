// tcpwin: flow control in action. The receiver accepts a connection and does
// not read. The sender writes in non-blocking mode until write() says EAGAIN.
// Then we look at where the bytes are: in the receiver's sk_receive_queue
// (SIOCINQ), in the sender's write queue (SIOCOUTQ), and what windows TCP
// advertises. Finally the receiver drains its queue and the window reopens.
// Usage: tcpwin [seconds to pause before draining]
#include <arpa/inet.h>
#include <errno.h>
#include <linux/sockios.h>
#include <linux/tcp.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

static void die(const char *what)
{
	perror(what);
	exit(1);
}

static void tcp_info(int fd, struct tcp_info *ti)
{
	socklen_t len = sizeof(*ti);

	memset(ti, 0, sizeof(*ti));
	if (getsockopt(fd, IPPROTO_TCP, TCP_INFO, ti, &len) < 0)
		die("TCP_INFO");
}

static int qlen(int fd, unsigned long req)
{
	int n;

	if (ioctl(fd, req, &n) < 0)
		die("ioctl");
	return n;
}

static int getint(int fd, int level, int opt)
{
	int v;
	socklen_t l = sizeof(v);

	getsockopt(fd, level, opt, &v, &l);
	return v;
}

static void report(const char *when, int snd, int rcv)
{
	struct tcp_info ts, tr;

	tcp_info(snd, &ts);
	tcp_info(rcv, &tr);
	printf("%s\n", when);
	printf("  sender:   SIOCOUTQ=%-8d sk_sndbuf=%-8d snd_wnd=%-8u "
	       "cwnd=%u probes=%u\n",
	       qlen(snd, SIOCOUTQ), getint(snd, SOL_SOCKET, SO_SNDBUF),
	       ts.tcpi_snd_wnd, ts.tcpi_snd_cwnd, ts.tcpi_probes);
	printf("  receiver: SIOCINQ=%-9d sk_rcvbuf=%-8d rcv_wnd=%-8u "
	       "rcv_wscale=%u\n",
	       qlen(rcv, SIOCINQ), getint(rcv, SOL_SOCKET, SO_RCVBUF),
	       tr.tcpi_rcv_wnd, tr.tcpi_rcv_wscale);
}

// ANCHOR: main
int main(int argc, char **argv)
{
	int pause_s = argc > 1 ? atoi(argv[1]) : 0;
	static char buf[65536];
	struct sockaddr_in a = { .sin_family = AF_INET };
	socklen_t alen = sizeof(a);
	long total = 0;
	int lfd, snd, rcv;
	ssize_t n;

	lfd = socket(AF_INET, SOCK_STREAM, 0);
	a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	if (bind(lfd, (struct sockaddr *)&a, sizeof(a)) < 0 || listen(lfd, 1) < 0)
		die("bind/listen");
	getsockname(lfd, (struct sockaddr *)&a, &alen);

	snd = socket(AF_INET, SOCK_STREAM, 0);
	if (connect(snd, (struct sockaddr *)&a, sizeof(a)) < 0)
		die("connect");
	rcv = accept(lfd, NULL, NULL);
	if (rcv < 0)
		die("accept");
	report("after connect:", snd, rcv);

	// Fill everything: the receiver never reads.
	for (;;) {
		n = send(snd, buf, sizeof(buf), MSG_DONTWAIT);
		if (n < 0) {
			if (errno == EAGAIN)
				break;
			die("send");
		}
		total += n;
	}
	usleep(300000);
	printf("\nsend() returned EAGAIN after %ld bytes\n", total);
	report("receiver does not read:", snd, rcv);
	fflush(stdout);
	sleep(pause_s);	// time to look at the sockets with ss

	// Drain the receive queue: the window reopens and queued data flows.
	long got = 0;

	while (got < total) {
		n = recv(rcv, buf, sizeof(buf), 0);
		if (n <= 0)
			die("recv");
		got += n;
	}
	usleep(100000);
	printf("\nreceiver read %ld bytes\n", got);
	report("after draining:", snd, rcv);
	return 0;
}
// ANCHOR_END: main
