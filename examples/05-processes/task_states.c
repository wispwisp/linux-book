// Put child processes into different states and read the states back
// from /proc/<pid>/status and /proc/<pid>/wchan, as ps does.
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>

static void show(const char *role, pid_t pid)
{
	char path[64], line[256], state[64] = "?", wchan[64] = "?";
	FILE *f;

	snprintf(path, sizeof(path), "/proc/%d/status", pid);
	if ((f = fopen(path, "r"))) {
		while (fgets(line, sizeof(line), f))
			if (sscanf(line, "State:\t%63[^\n]", state) == 1)
				break;
		fclose(f);
	}
	snprintf(path, sizeof(path), "/proc/%d/wchan", pid);
	if ((f = fopen(path, "r"))) {
		if (!fgets(wchan, sizeof(wchan), f))
			strcpy(wchan, "?");
		fclose(f);
	}
	printf("%-28s pid=%-7d %-18s wchan=%s\n", role, pid, state, wchan);
}

int main(void)
{
	pid_t running, sleeping, stopped, vforker, zombie;

	if ((running = fork()) == 0)
		for (;;)		/* burn CPU: TASK_RUNNING */
			;
	if ((sleeping = fork()) == 0) {
		pause();		/* TASK_INTERRUPTIBLE */
		_exit(0);
	}
	if ((stopped = fork()) == 0) {
		raise(SIGSTOP);		/* __TASK_STOPPED */
		_exit(0);
	}
	if ((vforker = fork()) == 0) {
		/* the vfork() parent waits in TASK_KILLABLE until the child
		 * calls _exit() or execve() */
		if (vfork() == 0) {
			sleep(2);
			_exit(0);
		}
		_exit(0);
	}
	if ((zombie = fork()) == 0)
		_exit(42);		/* EXIT_ZOMBIE until we wait for it */

	usleep(300 * 1000);		/* let all children reach their states */

	show("busy loop", running);
	show("pause()", sleeping);
	show("SIGSTOP", stopped);
	show("parent of vfork() child", vforker);
	show("exited, not waited for", zombie);

	kill(running, SIGKILL);
	kill(sleeping, SIGKILL);
	kill(stopped, SIGKILL);
	while (wait(NULL) > 0)
		;
	return 0;
}
