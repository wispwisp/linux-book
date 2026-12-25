/* sysvsem: System V semaphores - atomic sets of operations, sleeping
 * waiters and SEM_UNDO.
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/ipc.h>
#include <sys/sem.h>
#include <sys/wait.h>
#include <unistd.h>

union semun {		/* the caller must define it, see semctl(2) */
	int val;
	unsigned short *array;
};

static int val(int id, int n)
{
	return semctl(id, n, GETVAL);
}

int main(void)
{
	int id = semget(IPC_PRIVATE, 2, 0600);
	if (id < 0) {
		perror("semget");
		return 1;
	}

	// ANCHOR: atomic
	/* 1. Two operations in one semop() succeed together or not at all. */
	unsigned short init[2] = { 1, 0 };
	semctl(id, 0, SETALL, (union semun){ .array = init });
	struct sembuf both[2] = {
		{ .sem_num = 0, .sem_op = -1, .sem_flg = IPC_NOWAIT },
		{ .sem_num = 1, .sem_op = -1, .sem_flg = IPC_NOWAIT },
	};
	int r = semop(id, both, 2);
	printf("take both when sem1=0: %s, sem0=%d sem1=%d\n",
	       r < 0 ? strerror(errno) : "ok", val(id, 0), val(id, 1));
	// ANCHOR_END: atomic

	/* 2. A sleeping waiter: semncnt counts tasks blocked on decrement. */
	fflush(stdout);
	pid_t pid = fork();
	if (pid == 0) {
		struct sembuf take1 = { .sem_num = 1, .sem_op = -1 };
		semop(id, &take1, 1);	/* blocks until sem1 > 0 */
		_exit(0);
	}
	usleep(100000);
	printf("child sleeps in semop: semncnt(sem1)=%d\n", semctl(id, 1, GETNCNT));
	struct sembuf give1 = { .sem_num = 1, .sem_op = 1 };
	semop(id, &give1, 1);
	waitpid(pid, NULL, 0);
	printf("after +1 the child got it: sem1=%d\n", val(id, 1));

	// ANCHOR: undo
	/* 3. A process takes sem0 and dies without giving it back. */
	for (int undo = 0; undo <= 1; undo++) {
		semctl(id, 0, SETVAL, (union semun){ .val = 1 });
		fflush(stdout);
		if (fork() == 0) {
			struct sembuf take = { .sem_num = 0, .sem_op = -1,
					       .sem_flg = undo ? SEM_UNDO : 0 };
			semop(id, &take, 1);
			printf("%-12s child took sem0: sem0=%d, exits\n",
			       undo ? "SEM_UNDO:" : "no SEM_UNDO:", val(id, 0));
			fflush(stdout);
			_exit(0);	/* no semop(+1) */
		}
		wait(NULL);
		printf("%-12s after child exit: sem0=%d\n",
		       undo ? "SEM_UNDO:" : "no SEM_UNDO:", val(id, 0));
	}
	// ANCHOR_END: undo
	semctl(id, 0, IPC_RMID);
	return 0;
}
