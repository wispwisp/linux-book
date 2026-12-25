/*
 * epollherd: NTHR threads, each with its own epoll instance, watch the
 * same pipe. One byte is written. How many threads wake up, with and
 * without EPOLLEXCLUSIVE?
 */
#include <pthread.h>
#include <stdio.h>
#include <unistd.h>
#include <sys/epoll.h>

#define NTHR 8

static int p[2];
static unsigned mode;
static int woken;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_barrier_t ready;

static void *waiter(void *arg)
{
	struct epoll_event ev = { .events = EPOLLIN | mode }, out;
	int epfd = epoll_create1(0);

	(void)arg;
	epoll_ctl(epfd, EPOLL_CTL_ADD, p[0], &ev);
	pthread_barrier_wait(&ready);
	if (epoll_wait(epfd, &out, 1, 500) == 1) {	/* nobody reads the byte */
		pthread_mutex_lock(&lock);
		woken++;
		pthread_mutex_unlock(&lock);
	}
	close(epfd);
	return NULL;
}

static void run(const char *name, unsigned flags)
{
	pthread_t t[NTHR];
	int i;

	if (pipe(p) < 0)
		return;
	mode = flags;
	woken = 0;
	pthread_barrier_init(&ready, NULL, NTHR + 1);
	for (i = 0; i < NTHR; i++)
		pthread_create(&t[i], NULL, waiter, NULL);
	pthread_barrier_wait(&ready);
	usleep(100 * 1000);	/* let all threads fall asleep in epoll_wait() */
	if (write(p[1], "x", 1) != 1)
		return;
	for (i = 0; i < NTHR; i++)
		pthread_join(t[i], NULL);
	printf("%-16s %d of %d threads woke up\n", name, woken, NTHR);
	close(p[0]);
	close(p[1]);
	pthread_barrier_destroy(&ready);
}

int main(void)
{
	run("default:", 0);
	run("EPOLLEXCLUSIVE:", EPOLLEXCLUSIVE);
	return 0;
}
