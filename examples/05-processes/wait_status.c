// How the kernel encodes a child's fate in the wait status word.
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/prctl.h>
#include <sys/wait.h>

static void decode(const char *what, int status)
{
	printf("%-22s status=0x%04x  ", what, status);
	if (WIFEXITED(status))
		printf("exited, code %d\n", WEXITSTATUS(status));
	else if (WIFSIGNALED(status))
		printf("killed by signal %d%s\n", WTERMSIG(status),
		       WCOREDUMP(status) ? " (core dumped)" : "");
	else if (WIFSTOPPED(status))
		printf("stopped by signal %d\n", WSTOPSIG(status));
	else if (WIFCONTINUED(status))
		printf("continued\n");
}

int main(void)
{
	int status;
	pid_t pid;

	setvbuf(stdout, NULL, _IONBF, 0);	/* no buffered output to duplicate */

	/* _exit(3): the code goes to bits 8..15 */
	if ((pid = fork()) == 0)
		_exit(3);
	waitpid(pid, &status, 0);
	decode("_exit(3)", status);

	/* only the low 8 bits of the exit code survive */
	if ((pid = fork()) == 0)
		_exit(256 + 5);
	waitpid(pid, &status, 0);
	decode("_exit(261)", status);

	/* killed by a signal: the signal number goes to bits 0..6 */
	if ((pid = fork()) == 0) {
		pause();
		_exit(0);
	}
	kill(pid, SIGTERM);
	waitpid(pid, &status, 0);
	decode("kill(SIGTERM)", status);

	/* a crash; bit 7 would mark a core dump if one were written */
	if ((pid = fork()) == 0) {
		prctl(PR_SET_DUMPABLE, 0);	/* no core dump for this child */
		*(volatile int *)0 = 1;
		_exit(0);
	}
	waitpid(pid, &status, 0);
	decode("NULL dereference", status);

	/* stop and continue are reported only on request */
	if ((pid = fork()) == 0) {
		pause();
		_exit(0);
	}
	kill(pid, SIGSTOP);
	waitpid(pid, &status, WUNTRACED);
	decode("SIGSTOP + WUNTRACED", status);
	kill(pid, SIGCONT);
	waitpid(pid, &status, WCONTINUED);
	decode("SIGCONT + WCONTINUED", status);
	kill(pid, SIGKILL);
	waitpid(pid, &status, 0);
	decode("kill(SIGKILL)", status);
	return 0;
}
