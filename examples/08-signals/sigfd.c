// sigfd: signals as file descriptor events: signalfd + epoll event loop.
#define _GNU_SOURCE
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/signalfd.h>
#include <sys/wait.h>
#include <unistd.h>

static void show_fdinfo(int fd)
{
	char path[64], line[128];
	FILE *f;

	snprintf(path, sizeof(path), "/proc/self/fdinfo/%d", fd);
	f = fopen(path, "r");
	while (fgets(line, sizeof(line), f))
		printf("  fdinfo: %s", line);
	fclose(f);
}

int main(void)
{
	struct epoll_event ev = { .events = EPOLLIN }, out;
	int left = 3, sfd, ep;
	sigset_t mask;

	setvbuf(stdout, NULL, _IOLBF, 0);
	sigemptyset(&mask);
	sigaddset(&mask, SIGCHLD);
	sigaddset(&mask, SIGTERM);
	sigaddset(&mask, SIGUSR1);
	/* Without blocking, the default action or a handler would take the signal first. */
	sigprocmask(SIG_BLOCK, &mask, NULL);

	sfd = signalfd(-1, &mask, SFD_CLOEXEC);
	printf("signalfd = %d\n", sfd);
	show_fdinfo(sfd);

	ep = epoll_create1(EPOLL_CLOEXEC);
	ev.data.fd = sfd;
	epoll_ctl(ep, EPOLL_CTL_ADD, sfd, &ev);

	for (int i = 1; i <= 3; i++)
		if (fork() == 0)
			_exit(i);             /* three children exit at almost the same time */
	usleep(100000);
	kill(getpid(), SIGUSR1);

	for (;;) {
		struct signalfd_siginfo si;

		if (epoll_wait(ep, &out, 1, -1) != 1)
			continue;
		if (read(sfd, &si, sizeof(si)) != sizeof(si))
			continue;
		printf("read %s: ssi_pid=%u ssi_code=%d ssi_status=%d\n",
		       sigabbrev_np(si.ssi_signo), si.ssi_pid, si.ssi_code, si.ssi_status);

		if (si.ssi_signo == SIGCHLD) {
			/* One SIGCHLD may stand for several children: reap them all. */
			int status, n = 0;
			pid_t pid;

			while ((pid = waitpid(-1, &status, WNOHANG)) > 0) {
				printf("  reaped pid %d, exit code %d\n", pid, WEXITSTATUS(status));
				n++;
			}
			left -= n;
			printf("  %d child(ren) for this SIGCHLD, %d left\n", n, left);
			if (left == 0)
				kill(getpid(), SIGTERM);
		} else if (si.ssi_signo == SIGTERM) {
			printf("SIGTERM: leaving the event loop\n");
			break;
		}
	}
	return 0;
}
