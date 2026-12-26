/*
 * spawn.c - create N sleeping children and report when fork() fails.
 *
 * Inside a cgroup with pids.max the fork() that would exceed the limit
 * fails with EAGAIN.
 *
 * Usage: spawn n
 */
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

int main(int argc, char *argv[])
{
	int n = argc > 1 ? atoi(argv[1]) : 10, made = 0;
	pid_t *kids = calloc(n, sizeof(pid_t));

	for (int i = 0; i < n; i++) {
		pid_t pid = fork();

		if (pid < 0) {
			printf("fork #%d: %s\n", i + 1, strerror(errno));
			break;
		}
		if (pid == 0) {
			pause();	/* wait for SIGTERM */
			_exit(0);
		}
		kids[made++] = pid;
	}
	printf("created %d of %d children\n", made, n);
	for (int i = 0; i < made; i++)
		kill(kids[i], SIGTERM);
	while (wait(NULL) > 0)
		;
	free(kids);
	return made == n ? 0 : 1;
}
