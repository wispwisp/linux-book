// What survives execve()? Set up some process state, exec ourselves and
// print the same state again on the other side.
#define _GNU_SOURCE
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/prctl.h>

static void handler(int sig)
{
	(void)sig;
}

static const char *disposition(int sig)
{
	struct sigaction sa;
	sigaction(sig, NULL, &sa);
	if (sa.sa_handler == SIG_IGN)
		return "SIG_IGN";
	if (sa.sa_handler == SIG_DFL)
		return "SIG_DFL";
	return "handler";
}

static void report(const char *when, int fd_plain, int fd_cloexec)
{
	char comm[32] = "", cwd[256] = "";
	sigset_t blocked;
	FILE *f = fopen("/proc/self/comm", "r");

	if (f) {
		if (fgets(comm, sizeof(comm), f))
			comm[strcspn(comm, "\n")] = 0;
		fclose(f);
	}
	if (!getcwd(cwd, sizeof(cwd)))
		strcpy(cwd, "?");
	sigprocmask(SIG_BLOCK, NULL, &blocked);
	unsigned left = alarm(0);	/* read the remaining time ... */
	if (left)
		alarm(left);		/* ... and put it back */

	printf("%s: pid=%d ppid=%d comm=%s cwd=%s\n", when, getpid(), getppid(),
	       comm, cwd);
	printf("%s: fd %d %s, fd %d (O_CLOEXEC) %s\n", when,
	       fd_plain, fcntl(fd_plain, F_GETFD) != -1 ? "open" : "closed",
	       fd_cloexec, fcntl(fd_cloexec, F_GETFD) != -1 ? "open" : "closed");
	printf("%s: SIGINT=%s SIGTERM=%s SIGUSR1 %s, alarm %us left\n", when,
	       disposition(SIGINT), disposition(SIGTERM),
	       sigismember(&blocked, SIGUSR1) ? "blocked" : "not blocked", left);
	fflush(stdout);
}

int main(int argc, char **argv)
{
	if (argc > 1) {		/* second run, after execve() */
		report("after ", 3, 4);
		return 0;
	}

	int a = open("/dev/null", O_RDONLY);			/* fd 3 */
	int b = open("/dev/null", O_RDONLY | O_CLOEXEC);	/* fd 4 */
	signal(SIGINT, SIG_IGN);
	signal(SIGTERM, handler);
	sigset_t set;
	sigemptyset(&set);
	sigaddset(&set, SIGUSR1);
	sigprocmask(SIG_BLOCK, &set, NULL);
	alarm(100);
	prctl(PR_SET_NAME, "renamed");
	if (chdir("/tmp") != 0)
		perror("chdir");

	report("before", a, b);
	char *args[] = { argv[0], "after", NULL };
	execv("/proc/self/exe", args);
	perror("execv");
	return 1;
}
