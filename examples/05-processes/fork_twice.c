// fork() returns twice: 0 in the child, the child's PID in the parent.
// Both processes see the same virtual address of `counter`, but after the
// child writes to it the values differ: the page was copied on write.
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/wait.h>

static int counter = 100;

int main(void)
{
	printf("before fork: pid=%d ppid=%d &counter=%p\n",
	       getpid(), getppid(), (void *)&counter);
	fflush(stdout);		/* do not duplicate buffered output */

	pid_t pid = fork();
	if (pid < 0) {
		perror("fork");
		return 1;
	}
	if (pid == 0) {
		counter++;	/* write: the child gets its own copy of the page */
		printf("child:  fork()=%d pid=%d ppid=%d counter=%d &counter=%p\n",
		       pid, getpid(), getppid(), counter, (void *)&counter);
		exit(7);
	}

	int status;
	waitpid(pid, &status, 0);
	printf("parent: fork()=%d pid=%d counter=%d &counter=%p child exit=%d\n",
	       pid, getpid(), counter, (void *)&counter, WEXITSTATUS(status));
	return 0;
}
