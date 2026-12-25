/* fdpass: send an open file descriptor to another process with SCM_RIGHTS.
 * The parent opens a file and reads 3 bytes, the child receives the
 * descriptor and reads 3 more, then the parent reads again. The offsets
 * show that both descriptors refer to one struct file.
 */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

// ANCHOR: send
static void send_fd(int sock, int fd)
{
	char byte = 'F';
	struct iovec iov = { .iov_base = &byte, .iov_len = 1 };
	union {		/* properly aligned room for one cmsghdr + one int */
		struct cmsghdr align;
		char buf[CMSG_SPACE(sizeof(int))];
	} u;
	struct msghdr msg = {
		.msg_iov = &iov, .msg_iovlen = 1,
		.msg_control = u.buf, .msg_controllen = sizeof(u.buf),
	};
	struct cmsghdr *c = CMSG_FIRSTHDR(&msg);

	c->cmsg_level = SOL_SOCKET;
	c->cmsg_type = SCM_RIGHTS;
	c->cmsg_len = CMSG_LEN(sizeof(int));
	memcpy(CMSG_DATA(c), &fd, sizeof(int));
	if (sendmsg(sock, &msg, 0) != 1) {
		perror("sendmsg");
		exit(1);
	}
}
// ANCHOR_END: send

// ANCHOR: recv
static int recv_fd(int sock)
{
	char byte;
	struct iovec iov = { .iov_base = &byte, .iov_len = 1 };
	union {
		struct cmsghdr align;
		char buf[CMSG_SPACE(sizeof(int))];
	} u;
	struct msghdr msg = {
		.msg_iov = &iov, .msg_iovlen = 1,
		.msg_control = u.buf, .msg_controllen = sizeof(u.buf),
	};
	int fd;

	if (recvmsg(sock, &msg, MSG_CMSG_CLOEXEC) != 1) {
		perror("recvmsg");
		exit(1);
	}
	struct cmsghdr *c = CMSG_FIRSTHDR(&msg);
	if (!c || c->cmsg_type != SCM_RIGHTS) {
		fprintf(stderr, "no SCM_RIGHTS in the message\n");
		exit(1);
	}
	memcpy(&fd, CMSG_DATA(c), sizeof(int));
	return fd;
}
// ANCHOR_END: recv

static void show(const char *who, int fd)
{
	char buf[4] = "";
	char path[64], link[256];
	ssize_t n = read(fd, buf, 3);
	snprintf(path, sizeof(path), "/proc/self/fd/%d", fd);
	ssize_t l = readlink(path, link, sizeof(link) - 1);
	link[l > 0 ? l : 0] = '\0';
	const char *base = strrchr(link, '/');	/* keep the output short */
	printf("%-6s pid=%d fd=%d -> ...%s read \"%.*s\" offset now %ld\n", who, getpid(),
	       fd, base ? base : link, (int)(n > 0 ? n : 0), buf, (long)lseek(fd, 0, SEEK_CUR));
	fflush(stdout);
}

int main(int argc, char **argv)
{
	const char *name = argc > 1 ? argv[1] : "build/fdpass.txt";
	int sv[2];

	if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) < 0) {
		perror("socketpair");
		return 1;
	}
	pid_t pid = fork();
	if (pid == 0) {
		close(sv[0]);
		/* Occupy a few numbers so the received fd is clearly a new slot. */
		for (int i = 0; i < 3; i++)
			if (dup(0) < 0)
				_exit(1);
		int fd = recv_fd(sv[1]);
		show("child", fd);
		if (write(sv[1], "k", 1) != 1)	/* tell the parent we are done */
			_exit(1);
		_exit(0);
	}
	close(sv[1]);

	int fd = open(name, O_RDWR | O_CREAT | O_TRUNC, 0600);
	if (fd < 0 || write(fd, "0123456789", 10) != 10) {
		perror(name);
		return 1;
	}
	lseek(fd, 0, SEEK_SET);
	show("parent", fd);
	send_fd(sv[0], fd);
	char ack;
	if (read(sv[0], &ack, 1) != 1)
		return 1;
	show("parent", fd);
	waitpid(pid, NULL, 0);
	return 0;
}
