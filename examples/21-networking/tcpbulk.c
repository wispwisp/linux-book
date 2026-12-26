// tcpbulk: a bulk transfer over loopback, seen through TCP_INFO.
// Usage: tcpbulk [megabytes] [congestion-control]
// A child process receives and counts bytes; the parent sends and, at the
// end, prints what TCP learned: MSS, RTT, cwnd, ssthresh, buffer autotuning.
#include <arpa/inet.h>
#include <linux/tcp.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static void die(const char *what)
{
	perror(what);
	exit(1);
}

static int getint(int fd, int level, int opt)
{
	int v;
	socklen_t l = sizeof(v);

	getsockopt(fd, level, opt, &v, &l);
	return v;
}

static double now(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

int main(int argc, char **argv)
{
	long mb = argc > 1 ? atol(argv[1]) : 256;
	const char *cc = argc > 2 ? argv[2] : NULL;
	static char buf[128 * 1024];
	struct sockaddr_in a = { .sin_family = AF_INET };
	socklen_t alen = sizeof(a);
	int lfd, fd, pfd[2];
	char name[16] = "";
	socklen_t nl = sizeof(name);
	long left;
	pid_t pid;

	lfd = socket(AF_INET, SOCK_STREAM, 0);
	a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	if (bind(lfd, (struct sockaddr *)&a, sizeof(a)) < 0 || listen(lfd, 1) < 0)
		die("bind/listen");
	getsockname(lfd, (struct sockaddr *)&a, &alen);
	if (pipe(pfd) < 0)
		die("pipe");

	pid = fork();
	if (pid == 0) {
		// Receiver: report SO_RCVBUF before and after the transfer.
		long got = 0;
		ssize_t n;
		int c = accept(lfd, NULL, NULL);
		int before = getint(c, SOL_SOCKET, SO_RCVBUF);

		while ((n = read(c, buf, sizeof(buf))) > 0)
			got += n;
		dprintf(pfd[1], "receiver: %ld bytes, SO_RCVBUF %d -> %d\n", got,
			before, getint(c, SOL_SOCKET, SO_RCVBUF));
		_exit(0);
	}

	// ANCHOR: send
	fd = socket(AF_INET, SOCK_STREAM, 0);
	if (cc && setsockopt(fd, IPPROTO_TCP, TCP_CONGESTION, cc, strlen(cc)) < 0)
		die("TCP_CONGESTION");
	if (connect(fd, (struct sockaddr *)&a, sizeof(a)) < 0)
		die("connect");
	getsockopt(fd, IPPROTO_TCP, TCP_CONGESTION, name, &nl);

	double t0 = now();

	for (left = mb << 20; left > 0;) {
		ssize_t n = write(fd, buf, left < (long)sizeof(buf) ? left : (long)sizeof(buf));

		if (n < 0)
			die("write");
		left -= n;
	}

	struct tcp_info ti;
	socklen_t tl = sizeof(ti);

	getsockopt(fd, IPPROTO_TCP, TCP_INFO, &ti, &tl);
	double dt = now() - t0;

	shutdown(fd, SHUT_WR);
	waitpid(pid, NULL, 0);

	printf("congestion control: %s\n", name);
	printf("sent %ld MiB in %.3f s (%.1f Gbit/s)\n", mb, dt,
	       mb * 8.0 * 1048576 / dt / 1e9);
	printf("snd_mss=%u rtt=%uus rttvar=%uus rto=%ums\n", ti.tcpi_snd_mss,
	       ti.tcpi_rtt, ti.tcpi_rttvar, ti.tcpi_rto / 1000);
	printf("cwnd=%u ssthresh=%u segs_out=%u retrans=%u\n", ti.tcpi_snd_cwnd,
	       ti.tcpi_snd_ssthresh, ti.tcpi_segs_out, ti.tcpi_total_retrans);
	printf("sender: SO_SNDBUF=%d\n", getint(fd, SOL_SOCKET, SO_SNDBUF));
	// ANCHOR_END: send

	ssize_t n = read(pfd[0], buf, sizeof(buf) - 1);

	if (n > 0)
		fwrite(buf, 1, n, stdout);
	return 0;
}
