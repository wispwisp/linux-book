// defaults: what the default action (SIG_DFL) of each signal does to a process.
#define _GNU_SOURCE
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static void report(int sig)
{
	pid_t pid = fork();
	int status;

	if (pid == 0) {
		/* Not dumpable: a core-dump signal kills us without writing a core. */
		prctl(PR_SET_DUMPABLE, 0);
		for (;;)
			pause();
	}
	usleep(20000);                     /* let the child reach pause() */
	kill(pid, sig);
	usleep(50000);

	if (sig >= SIGRTMIN)
		printf("RTMIN+%-2d (%2d): ", sig - SIGRTMIN, sig);
	else
		printf("%-8s (%2d): ", sigabbrev_np(sig), sig);
	if (waitpid(pid, &status, WNOHANG | WUNTRACED) == 0) {
		printf("ignored, child still running\n");
	} else if (WIFSIGNALED(status)) {
		printf("terminated by signal %d%s\n", WTERMSIG(status),
		       WCOREDUMP(status) ? " (core dumped)" : "");
		return;
	} else if (WIFSTOPPED(status)) {
		printf("stopped by signal %d", WSTOPSIG(status));
		kill(pid, SIGCONT);
		if (waitpid(pid, &status, WCONTINUED) > 0 && WIFCONTINUED(status))
			printf(", continued by SIGCONT");
		printf("\n");
	}
	kill(pid, SIGKILL);
	waitpid(pid, &status, 0);
}

int main(void)
{
	int sigs[] = { SIGHUP, SIGINT, SIGQUIT, SIGILL, SIGABRT, SIGKILL, SIGUSR1,
		       SIGSEGV, SIGPIPE, SIGALRM, SIGTERM, SIGCHLD, SIGCONT, SIGSTOP,
		       SIGTSTP, SIGURG, SIGXCPU, SIGWINCH, SIGSYS, SIGRTMIN, SIGRTMAX };

	setvbuf(stdout, NULL, _IONBF, 0);
	for (unsigned i = 0; i < sizeof(sigs) / sizeof(sigs[0]); i++)
		report(sigs[i]);
	return 0;
}
