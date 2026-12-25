// posix_spawn() a program and wait for it; run under strace to see
// which clone flags glibc uses.
#include <spawn.h>
#include <stdio.h>
#include <sys/wait.h>

extern char **environ;

int main(void)
{
	char *argv[] = { "true", NULL };
	pid_t pid;
	int status;

	int err = posix_spawn(&pid, "/bin/true", NULL, NULL, argv, environ);
	if (err) {
		fprintf(stderr, "posix_spawn: error %d\n", err);
		return 1;
	}
	waitpid(pid, &status, 0);
	return WEXITSTATUS(status);
}
