// The same child function run with different clone() flags: does the
// parent see the child's write to memory and its close() of a descriptor?
#define _GNU_SOURCE
#include <fcntl.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/wait.h>

#define STACK_SIZE (256 * 1024)

static int value = 1;
static int fd;

static int child(void *arg)
{
	(void)arg;
	value = 2;	/* write to a global variable */
	close(fd);	/* close a descriptor inherited from the parent */
	return 0;
}

static void run(const char *name, int flags)
{
	char *stack = mmap(NULL, STACK_SIZE, PROT_READ | PROT_WRITE,
			   MAP_PRIVATE | MAP_ANONYMOUS | MAP_STACK, -1, 0);
	if (stack == MAP_FAILED) {
		perror("mmap");
		exit(1);
	}
	value = 1;
	fd = open("/dev/null", O_RDONLY);

	/* the stack grows down: pass the top of the area */
	pid_t pid = clone(child, stack + STACK_SIZE, flags | SIGCHLD, NULL);
	if (pid < 0) {
		perror("clone");
		exit(1);
	}
	waitpid(pid, NULL, 0);

	int open_in_parent = fcntl(fd, F_GETFD) != -1;
	printf("%-26s value=%d fd %d %s\n", name, value, fd,
	       open_in_parent ? "still open" : "closed by child");
	if (open_in_parent)
		close(fd);
	munmap(stack, STACK_SIZE);
}

int main(void)
{
	run("0 (like fork)", 0);
	run("CLONE_VM", CLONE_VM);
	run("CLONE_FILES", CLONE_FILES);
	run("CLONE_VM|CLONE_FILES", CLONE_VM | CLONE_FILES);
	return 0;
}
