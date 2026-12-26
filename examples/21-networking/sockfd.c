// sockfd: follow a TCP socket from the file descriptor to the kernel objects.
// Shows that a socket is a file of type S_IFSOCK in sockfs, that its inode
// number is how /proc/net/tcp names it, and that the kernel doubles SO_RCVBUF.
#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

static void die(const char *what)
{
	perror(what);
	exit(1);
}

// Find the line of /proc/net/tcp whose inode column equals ino.
static void show_proc_net_tcp(unsigned long ino)
{
	FILE *f = fopen("/proc/net/tcp", "r");
	char line[512];

	if (!f)
		die("/proc/net/tcp");
	while (fgets(line, sizeof(line), f)) {
		char local[64], remote[64];
		unsigned int st;
		unsigned long inode;

		// sl local rem st tx:rx tr:when retrnsmt uid timeout inode
		if (sscanf(line, "%*s %63s %63s %x %*s %*s %*s %*s %*s %lu",
			   local, remote, &st, &inode) != 4)
			continue;
		if (inode == ino)
			printf("/proc/net/tcp: local=%s remote=%s st=%02X inode=%lu\n",
			       local, remote, st, inode);
	}
	fclose(f);
}

// ANCHOR: main
int main(void)
{
	struct sockaddr_in a = { .sin_family = AF_INET };
	socklen_t alen = sizeof(a);
	char path[64], link[64];
	struct stat sb;
	int fd, v;
	socklen_t vl = sizeof(v);
	ssize_t n;

	fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0)
		die("socket");

	// The descriptor points to a struct file; fstat() shows its inode.
	if (fstat(fd, &sb) < 0)
		die("fstat");
	snprintf(path, sizeof(path), "/proc/self/fd/%d", fd);
	n = readlink(path, link, sizeof(link) - 1);
	if (n < 0)
		die("readlink");
	link[n] = '\0';
	printf("fd %d -> %s, S_ISSOCK=%d, st_ino=%lu, st_dev=%lu\n", fd, link,
	       S_ISSOCK(sb.st_mode), (unsigned long)sb.st_ino,
	       (unsigned long)sb.st_dev);

	// What inet_create() chose for us when protocol was 0.
	getsockopt(fd, SOL_SOCKET, SO_DOMAIN, &v, &vl);
	printf("SO_DOMAIN=%d (AF_INET=%d)", v, AF_INET);
	getsockopt(fd, SOL_SOCKET, SO_TYPE, &v, &vl);
	printf(" SO_TYPE=%d (SOCK_STREAM=%d)", v, SOCK_STREAM);
	getsockopt(fd, SOL_SOCKET, SO_PROTOCOL, &v, &vl);
	printf(" SO_PROTOCOL=%d (IPPROTO_TCP=%d)\n", v, IPPROTO_TCP);

	// Default buffer sizes come from tcp_rmem[1] and tcp_wmem[1].
	getsockopt(fd, SOL_SOCKET, SO_RCVBUF, &v, &vl);
	printf("default SO_RCVBUF=%d", v);
	getsockopt(fd, SOL_SOCKET, SO_SNDBUF, &v, &vl);
	printf(" SO_SNDBUF=%d\n", v);

	// The kernel stores twice the requested value (__sock_set_rcvbuf()).
	v = 10000;
	setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &v, sizeof(v));
	getsockopt(fd, SOL_SOCKET, SO_RCVBUF, &v, &vl);
	printf("setsockopt(SO_RCVBUF, 10000) -> getsockopt = %d\n", v);

	// bind to an ephemeral port on loopback and listen.
	a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	if (bind(fd, (struct sockaddr *)&a, sizeof(a)) < 0)
		die("bind");
	if (listen(fd, 16) < 0)
		die("listen");
	getsockname(fd, (struct sockaddr *)&a, &alen);
	printf("listening on 127.0.0.1:%u (hex port %04X)\n",
	       ntohs(a.sin_port), ntohs(a.sin_port));

	show_proc_net_tcp(sb.st_ino);
	close(fd);
	return 0;
}
// ANCHOR_END: main
