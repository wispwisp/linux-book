/*
 * blockread: a child blocks in read() on an empty pipe; the parent
 * looks at the child's state and wait channel through /proc and then
 * writes into the pipe to wake it up.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/wait.h>

static double now(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

/* Print the state letter (3rd field of stat) and wchan of a task. */
static void show(pid_t pid)
{
	char path[64], buf[512], wchan[128] = "";
	FILE *f;

	snprintf(path, sizeof(path), "/proc/%d/stat", pid);
	f = fopen(path, "r");
	if (!f || !fgets(buf, sizeof(buf), f)) {
		perror(path);
		exit(1);
	}
	fclose(f);
	snprintf(path, sizeof(path), "/proc/%d/wchan", pid);
	f = fopen(path, "r");
	if (f) {
		if (!fgets(wchan, sizeof(wchan), f))
			wchan[0] = 0;
		fclose(f);
	}
	/* the state follows the closing parenthesis of comm */
	printf("parent: child %d state %c, wchan %s\n", pid,
	       strrchr(buf, ')')[2], wchan);
	fflush(stdout);
}

int main(void)
{
	int p[2];
	pid_t pid;

	if (pipe(p) < 0) {
		perror("pipe");
		return 1;
	}
	pid = fork();
	if (pid == 0) {
		char buf[64];
		double t0 = now();
		ssize_t n;

		close(p[1]);
		n = read(p[0], buf, sizeof(buf));	/* blocks: pipe is empty */
		printf("child: read() returned %zd after %.3f s: %.*s\n",
		       n, now() - t0, (int)(n > 0 ? n : 0), buf);
		return 0;
	}
	close(p[0]);
	usleep(300 * 1000);	/* let the child reach read() and fall asleep */
	show(pid);
	if (write(p[1], "wake up", 7) != 7)
		perror("write");
	waitpid(pid, NULL, 0);
	return 0;
}
