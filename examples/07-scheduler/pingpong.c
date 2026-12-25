/*
 * Two tasks pass a byte back and forth through two pipes. Each pass blocks
 * the sender in read() and wakes the receiver, so every pass is one voluntary
 * context switch. Pinned to one CPU, the time per pass is the cost of
 * read+write plus wakeup plus schedule() plus the switch itself.
 *
 * usage: pingpong [-t] [-c cpuA] [-C cpuB] [-n passes]
 *   -t   use a second thread instead of a second process (no mm switch)
 */
#include "sched_util.h"
#include <pthread.h>
#include <sys/syscall.h>
#include <sys/wait.h>

static int ab[2], ba[2];	/* A->B and B->A pipes */
static long n = 200000;
static int cpu_b = 0;

// ANCHOR: loops
static void side_b(void)
{
	char c;

	pin_to_cpu(cpu_b);
	for (long i = 0; i < n; i++) {
		if (read(ab[0], &c, 1) != 1 || write(ba[1], &c, 1) != 1)
			die("side B");
	}
}
// ANCHOR_END: loops

static void *thread_b(void *arg)
{
	(void)arg;
	side_b();
	return NULL;
}

int main(int argc, char **argv)
{
	int use_thread = 0, cpu_a = 0, opt;
	long long t0, t1;
	pthread_t th;
	pid_t pid = 0;
	char c = 'x';

	while ((opt = getopt(argc, argv, "tc:C:n:")) != -1) {
		switch (opt) {
		case 't': use_thread = 1; break;
		case 'c': cpu_a = atoi(optarg); break;
		case 'C': cpu_b = atoi(optarg); break;
		case 'n': n = atol(optarg); break;
		default: return 2;
		}
	}
	if (pipe(ab) || pipe(ba))
		die("pipe");
	pin_to_cpu(cpu_a);

	if (use_thread) {
		if (pthread_create(&th, NULL, thread_b, NULL))
			die("pthread_create");
	} else {
		pid = fork();
		if (pid < 0)
			die("fork");
		if (pid == 0) {
			side_b();
			_exit(0);
		}
	}

	pid_t me = syscall(SYS_gettid);
	long long v0 = status_field(me, "voluntary_ctxt_switches");
	long long i0 = status_field(me, "nonvoluntary_ctxt_switches");

	// ANCHOR: main_loop
	t0 = now_ns();
	for (long i = 0; i < n; i++) {
		if (write(ab[1], &c, 1) != 1 || read(ba[0], &c, 1) != 1)
			die("side A");
	}
	t1 = now_ns();
	// ANCHOR_END: main_loop

	long long v1 = status_field(me, "voluntary_ctxt_switches");
	long long i1 = status_field(me, "nonvoluntary_ctxt_switches");

	if (use_thread)
		pthread_join(th, NULL);
	else
		waitpid(pid, NULL, 0);

	printf("%s, CPU %d <-> CPU %d, %ld round trips\n",
	       use_thread ? "threads" : "processes", cpu_a, cpu_b, n);
	printf("  %.0f ns per round trip, %.0f ns per one-way pass\n",
	       (double)(t1 - t0) / n, (double)(t1 - t0) / n / 2);
	printf("  switches of A during the loop: voluntary %lld, involuntary %lld\n",
	       v1 - v0, i1 - i0);
	return 0;
}
