/* psem: a named POSIX semaphore. It is a small file in /dev/shm that both
 * processes map; sem_wait() sleeps in futex() only when the value is 0.
 */
#include <fcntl.h>
#include <semaphore.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

int main(void)
{
	char name[64], path[80];
	snprintf(name, sizeof(name), "/ipc-demo-%d", getpid());
	snprintf(path, sizeof(path), "/dev/shm/sem.%s", name + 1);

	// ANCHOR: open
	sem_t *s = sem_open(name, O_CREAT | O_EXCL, 0600, 0);
	if (s == SEM_FAILED) {
		perror("sem_open");
		return 1;
	}
	struct stat st;
	if (stat(path, &st) == 0)
		printf("%s: %lld bytes, sizeof(sem_t)=%zu\n", path, (long long)st.st_size,
		       sizeof(sem_t));
	// ANCHOR_END: open
	fflush(stdout);
	pid_t pid = fork();
	if (pid == 0) {
		sem_wait(s);	/* value is 0: the child sleeps in futex() */
		printf("child: got the semaphore\n");
		fflush(stdout);
		_exit(0);
	}
	usleep(100000);
	printf("parent: sem_post\n");
	fflush(stdout);
	sem_post(s);
	waitpid(pid, NULL, 0);
	sem_post(s);	/* nobody waits now: no system call at all */
	sem_wait(s);
	sem_unlink(name);
	return 0;
}
