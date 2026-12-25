// Who adopts an orphan? PID 1 of the namespace, or the nearest ancestor
// that declared itself a "child subreaper" with prctl().
#include <stdio.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>

int main(int argc, char *argv[])
{
	int subreaper = !(argc > 1 && !strcmp(argv[1], "-n"));

	setvbuf(stdout, NULL, _IONBF, 0);	// output survives _exit() and pipes

	// ANCHOR: main
	if (subreaper && prctl(PR_SET_CHILD_SUBREAPER, 1) != 0) {
		perror("prctl");
		return 1;
	}
	printf("parent:     pid=%d subreaper=%d\n", getpid(), subreaper);

	pid_t child = fork();
	if (child == 0) {
		if (fork() == 0) {
			sleep(1);	// let our parent exit first
			printf("grandchild: pid=%d ppid=%d\n", getpid(), getppid());
			_exit(42);
		}
		printf("child:      pid=%d exits, leaving an orphan\n", getpid());
		_exit(0);
	}
	waitpid(child, NULL, 0);

	int st;
	pid_t w;
	while ((w = wait(&st)) > 0)	// only a subreaper gets the orphan here
		printf("parent:     reaped pid=%d status=%d\n", w, WEXITSTATUS(st));
	if (!subreaper)
		sleep(2);	// give the orphan time to print
	// ANCHOR_END: main
	return 0;
}
