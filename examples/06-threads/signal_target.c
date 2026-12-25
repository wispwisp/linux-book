// A signal sent to the process goes to any thread that does not block it.
// A signal sent to a thread (tgkill) goes exactly to that thread.
#define _GNU_SOURCE
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <sys/syscall.h>
#include <unistd.h>

static volatile sig_atomic_t handled_by;

static void handler(int sig)
{
	(void)sig;
	handled_by = gettid();
}

static void *worker(void *arg)
{
	(void)arg;
	printf("worker tid=%d does not block SIGUSR1\n", gettid());
	for (;;)
		pause();                       // SIGUSR1 is not blocked here
	return NULL;
}

int main(void)
{
	struct sigaction sa = { .sa_handler = handler };
	sigaction(SIGUSR1, &sa, NULL);

	pthread_t t;
	pthread_create(&t, NULL, worker, NULL);   // inherits the empty mask

	sigset_t set;
	sigemptyset(&set);
	sigaddset(&set, SIGUSR1);
	pthread_sigmask(SIG_BLOCK, &set, NULL);   // the main thread blocks SIGUSR1
	sleep(1);

	printf("main tid=%d blocks SIGUSR1\n", gettid());
	kill(getpid(), SIGUSR1);                  // process-directed: shared_pending
	sleep(1);
	printf("kill(getpid()):   handled by tid=%d\n", (int)handled_by);

	handled_by = 0;
	syscall(SYS_tgkill, getpid(), gettid(), SIGUSR1); // thread-directed: our pending
	sigset_t pend;
	sigpending(&pend);
	printf("tgkill(main tid): handled_by=%d, pending in main: %s\n", (int)handled_by,
	       sigismember(&pend, SIGUSR1) ? "yes" : "no");
	return 0;
}
