// Refer to a child through a pidfd: signal it, poll for its exit and
// collect the status, all without using its numeric PID again.
#define _GNU_SOURCE
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <sys/wait.h>

int main(void)
{
	pid_t pid = fork();
	if (pid == 0) {
		pause();
		_exit(0);
	}

	int pidfd = syscall(SYS_pidfd_open, pid, 0);
	if (pidfd < 0) {
		perror("pidfd_open");
		return 1;
	}
	printf("child %d, pidfd %d\n", pid, pidfd);

	struct pollfd pfd = { .fd = pidfd, .events = POLLIN };
	printf("poll before kill: %d\n", poll(&pfd, 1, 100));

	syscall(SYS_pidfd_send_signal, pidfd, SIGTERM, NULL, 0);
	int n = poll(&pfd, 1, 1000);
	printf("poll after kill:  %d (revents=%s)\n", n,
	       pfd.revents & POLLIN ? "POLLIN" : "none");

	siginfo_t si;
	if (waitid(P_PIDFD, pidfd, &si, WEXITED) == 0)
		printf("waitid: pid=%d code=%s status=%d\n", si.si_pid,
		       si.si_code == CLD_KILLED ? "CLD_KILLED" : "other",
		       si.si_status);
	close(pidfd);
	return 0;
}
