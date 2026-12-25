/* boundaries: two writes of 5 bytes, one read of 100 bytes, for each
 * type of UNIX domain socket. Streams merge writes, datagrams do not.
 */
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

// ANCHOR: try
static void try(int type, const char *name)
{
	int sv[2];
	char buf[100];

	if (socketpair(AF_UNIX, type, 0, sv) < 0) {
		perror("socketpair");
		return;
	}
	if (write(sv[0], "hello", 5) != 5 || write(sv[0], "world", 5) != 5) {
		perror("write");
		return;
	}
	/* read() on the other end: how much comes back at once? */
	ssize_t n = read(sv[1], buf, sizeof(buf));
	printf("%-15s first read=%zd \"%.*s\"", name, n, (int)n, buf);
	/* Is anything left? Datagrams keep the second message. */
	n = recv(sv[1], buf, sizeof(buf), MSG_DONTWAIT);
	if (n < 0)
		printf("  second read: nothing left\n");
	else
		printf("  second read=%zd \"%.*s\"\n", n, (int)n, buf);
	close(sv[0]);
	close(sv[1]);
}
// ANCHOR_END: try

int main(void)
{
	try(SOCK_STREAM, "SOCK_STREAM");
	try(SOCK_SEQPACKET, "SOCK_SEQPACKET");
	try(SOCK_DGRAM, "SOCK_DGRAM");
	return 0;
}
