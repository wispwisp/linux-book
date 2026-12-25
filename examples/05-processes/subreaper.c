// Who becomes the parent of an orphan? Run once as is and once with
// "-s" to make this process a child subreaper first.
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/prctl.h>
#include <sys/wait.h>

int main(int argc, char **argv)
{
	int subreaper = argc > 1 && strcmp(argv[1], "-s") == 0;
	int fds[2];

	if (subreaper)
		prctl(PR_SET_CHILD_SUBREAPER, 1);
	printf("top:        pid=%d subreaper=%d\n", getpid(), subreaper);
	fflush(stdout);
	if (pipe(fds) != 0)
		return 1;

	pid_t middle = fork();
	if (middle == 0) {
		if (fork() == 0) {			/* grandchild */
			close(fds[0]);
			printf("grandchild: pid=%d ppid=%d\n", getpid(), getppid());
			fflush(stdout);
			sleep(1);			/* the middle process dies */
			printf("grandchild: ppid after its parent died: %d\n",
			       getppid());
			fflush(stdout);
			close(fds[1]);			/* EOF for the top process */
			_exit(0);
		}
		printf("middle:     pid=%d exits now\n", getpid());
		fflush(stdout);
		_exit(0);
	}
	close(fds[1]);
	waitpid(middle, NULL, 0);

	char c;
	while (read(fds[0], &c, 1) > 0)		/* wait until the grandchild is done */
		;
	if (subreaper) {
		pid_t pid = wait(NULL);			/* the orphan is our child now */
		printf("top:        reaped orphan %d\n", pid);
	}
	return 0;
}
