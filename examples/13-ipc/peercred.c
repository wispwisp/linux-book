/* peercred: a server on an abstract UNIX socket learns who the client is.
 * SO_PEERCRED gives the credentials saved at connect(); SCM_CREDENTIALS
 * carries the sender's credentials with a message (needs SO_PASSCRED).
 */
#define _GNU_SOURCE
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

static socklen_t make_addr(struct sockaddr_un *a, const char *name)
{
	memset(a, 0, sizeof(*a));
	a->sun_family = AF_UNIX;
	/* Abstract address: sun_path starts with '\0', no file is created. */
	strncpy(a->sun_path + 1, name, sizeof(a->sun_path) - 2);
	return offsetof(struct sockaddr_un, sun_path) + 1 + strlen(name);
}

static void show_proc_net_unix(const char *name)
{
	char line[512];
	FILE *f = fopen("/proc/net/unix", "r");

	if (!f)
		return;
	if (fgets(line, sizeof(line), f))
		fputs(line, stdout);	/* header */
	while (fgets(line, sizeof(line), f))
		if (strstr(line, name))
			fputs(line, stdout);
	fclose(f);
}

int main(void)
{
	char name[64];
	struct sockaddr_un addr;
	snprintf(name, sizeof(name), "ipc-demo-%d", getpid());
	socklen_t len = make_addr(&addr, name);

	int srv = socket(AF_UNIX, SOCK_STREAM, 0);
	if (srv < 0 || bind(srv, (struct sockaddr *)&addr, len) < 0 || listen(srv, 4) < 0) {
		perror("server");
		return 1;
	}
	pid_t pid = fork();
	if (pid == 0) {
		int c = socket(AF_UNIX, SOCK_STREAM, 0);
		if (c < 0 || connect(c, (struct sockaddr *)&addr, len) < 0) {
			perror("connect");
			_exit(1);
		}
		if (write(c, "hi", 2) != 2)
			_exit(1);
		char b;
		if (read(c, &b, 1) < 0)	/* wait until the server is done */
			_exit(1);
		_exit(0);
	}
	int s = accept(srv, NULL, NULL);
	if (s < 0) {
		perror("accept");
		return 1;
	}
	// ANCHOR: peercred
	struct ucred uc;
	socklen_t ul = sizeof(uc);
	getsockopt(s, SOL_SOCKET, SO_PEERCRED, &uc, &ul);
	printf("server pid=%d, client pid=%d\n", getpid(), pid);
	printf("SO_PEERCRED:     pid=%d uid=%d gid=%d\n", uc.pid, uc.uid, uc.gid);
	// ANCHOR_END: peercred

	/* SCM_CREDENTIALS: ask the kernel to attach credentials to messages. */
	int one = 1;
	setsockopt(s, SOL_SOCKET, SO_PASSCRED, &one, sizeof(one));
	char data[8];
	union {
		struct cmsghdr align;
		char buf[CMSG_SPACE(sizeof(struct ucred))];
	} u;
	struct iovec iov = { .iov_base = data, .iov_len = sizeof(data) };
	struct msghdr msg = {
		.msg_iov = &iov, .msg_iovlen = 1,
		.msg_control = u.buf, .msg_controllen = sizeof(u.buf),
	};
	if (recvmsg(s, &msg, 0) > 0) {
		struct cmsghdr *c = CMSG_FIRSTHDR(&msg);
		if (c && c->cmsg_type == SCM_CREDENTIALS) {
			memcpy(&uc, CMSG_DATA(c), sizeof(uc));
			printf("SCM_CREDENTIALS: pid=%d uid=%d gid=%d\n", uc.pid, uc.uid, uc.gid);
		} else {
			printf("SCM_CREDENTIALS: none\n");
		}
	}
	show_proc_net_unix(name);
	if (write(s, "x", 1) != 1)
		return 1;
	waitpid(pid, NULL, 0);
	return 0;
}
