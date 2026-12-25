// Two processes, one virtual address, two different values.
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

static int value = 1;

int main(void)
{
	pid_t pid = fork();
	if (pid < 0) {
		perror("fork");
		return 1;
	}
	if (pid == 0) {
		value = 2;		/* COW: the child gets its own copy of the page */
		printf("child : &value=%p value=%d\n", (void *)&value, value);
		return 0;
	}
	waitpid(pid, NULL, 0);
	printf("parent: &value=%p value=%d\n", (void *)&value, value);
	return 0;
}
