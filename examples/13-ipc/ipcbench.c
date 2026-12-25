/* ipcbench: round-trip latency and throughput of IPC mechanisms.
 * Usage: ipcbench lat [ROUNDS] [same]   ping-pong of 1-byte messages
 *        ipcbench bw  [MIB]             bulk transfer, 64 KiB chunks
 * "same" pins both processes to CPU 0; by default the scheduler places them.
 */
#define _GNU_SOURCE
#include <fcntl.h>
#include <linux/futex.h>
#include <mqueue.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/ipc.h>
#include <sys/mman.h>
#include <sys/msg.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static long rounds = 100000;
static int pin;	/* 1: both processes on CPU 0 */

static double now(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec + t.tv_nsec / 1e9;
}

static void pin_to(int cpu)
{
	cpu_set_t s;
	CPU_ZERO(&s);
	CPU_SET(cpu, &s);
	sched_setaffinity(0, sizeof(s), &s);
}

/* A transport: two one-way channels, "ab" (parent -> child) and "ba". */
struct chan {
	const char *name;
	void (*setup)(void);
	void (*send)(int dir);		/* dir 0: parent -> child, 1: back */
	void (*recv)(int dir);
};

static int fds[4];	/* generic descriptors used by the transports */

static void xwrite(int fd, const void *p, size_t n)
{
	if (write(fd, p, n) != (ssize_t)n) {
		perror("write");
		exit(1);
	}
}

static void xread(int fd, void *p, size_t n)
{
	if (read(fd, p, n) <= 0) {
		perror("read");
		exit(1);
	}
}

/* pipe: two pipes */
static void pipe_setup(void)
{
	if (pipe(fds) || pipe(fds + 2))
		exit(1);
}
static void pipe_send(int d) { char c = 1; xwrite(fds[d ? 3 : 1], &c, 1); }
static void pipe_recv(int d) { char c; xread(fds[d ? 2 : 0], &c, 1); }

/* UNIX socket pair: one bidirectional channel */
static int sock_type;
static void sock_setup(void)
{
	if (socketpair(AF_UNIX, sock_type, 0, fds))
		exit(1);
}
static void stream_setup(void) { sock_type = SOCK_STREAM; sock_setup(); }
static void dgram_setup(void) { sock_type = SOCK_DGRAM; sock_setup(); }
static void sock_send(int d) { char c = 1; xwrite(fds[d ? 1 : 0], &c, 1); }
static void sock_recv(int d) { char c; xread(fds[d ? 0 : 1], &c, 1); }

/* eventfd: two counters */
static void efd_setup(void)
{
	fds[0] = eventfd(0, 0);
	fds[1] = eventfd(0, 0);
}
static void efd_send(int d) { uint64_t v = 1; xwrite(fds[d], &v, 8); }
static void efd_recv(int d) { uint64_t v; xread(fds[d], &v, 8); }

/* System V message queue: one queue, the type selects the direction */
static int msqid;
struct m { long type; char c; };
static void msg_setup(void) { msqid = msgget(IPC_PRIVATE, 0600); }
static void msg_send(int d)
{
	struct m m = { .type = d + 1 };
	if (msgsnd(msqid, &m, 1, 0))
		exit(1);
}
static void msg_recv(int d)
{
	struct m m;
	if (msgrcv(msqid, &m, 1, d + 1, 0) < 0)
		exit(1);
}

/* POSIX message queues: two queues */
static mqd_t mq[2];
static void mq_setup(void)
{
	struct mq_attr a = { .mq_maxmsg = 4, .mq_msgsize = 8 };
	char n[64];
	for (int i = 0; i < 2; i++) {
		snprintf(n, sizeof(n), "/ipcbench-%d-%d", getpid(), i);
		mq[i] = mq_open(n, O_RDWR | O_CREAT | O_EXCL, 0600, &a);
		mq_unlink(n);	/* keep the descriptors, drop the names */
		if (mq[i] == (mqd_t)-1)
			exit(1);
	}
}
static void mq_snd(int d) { if (mq_send(mq[d], "x", 1, 0)) exit(1); }
static void mq_rcv(int d) { char b[8]; if (mq_receive(mq[d], b, 8, NULL) < 0) exit(1); }

/* futex in shared memory: a turn word, the waiter sleeps in FUTEX_WAIT */
static _Atomic uint32_t *turn;
static void shm_setup(void)
{
	turn = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	*turn = 0;
}
static void futex_send(int d)
{
	atomic_store(turn, d ? 0 : 1);	/* whose turn it is now */
	syscall(SYS_futex, turn, FUTEX_WAKE, 1, NULL, NULL, 0);
}
static void futex_recv(int d)
{
	uint32_t want = d ? 0 : 1;
	while (atomic_load(turn) != want)
		syscall(SYS_futex, turn, FUTEX_WAIT, !want, NULL, NULL, 0);
}
/* busy waiting in shared memory: no system calls at all */
static void spin_send(int d) { atomic_store(turn, d ? 0 : 1); }
static void spin_recv(int d)
{
	uint32_t want = d ? 0 : 1;
	while (atomic_load(turn) != want)
		;
}

static struct chan chans[] = {
	{ "pipe",            pipe_setup,   pipe_send,  pipe_recv },
	{ "unix stream",     stream_setup, sock_send,  sock_recv },
	{ "unix dgram",      dgram_setup,  sock_send,  sock_recv },
	{ "eventfd",         efd_setup,    efd_send,   efd_recv },
	{ "sysv msg",        msg_setup,    msg_send,   msg_recv },
	{ "posix mq",        mq_setup,     mq_snd,     mq_rcv },
	{ "shm + futex",     shm_setup,    futex_send, futex_recv },
	{ "shm spin",        shm_setup,    spin_send,  spin_recv },
};

// ANCHOR: lat
static void latency(struct chan *c)
{
	c->setup();
	pid_t pid = fork();
	if (pid == 0) {
		if (pin)
			pin_to(0);
		for (long i = 0; i < rounds; i++) {
			c->recv(0);
			c->send(1);
		}
		_exit(0);
	}
	if (pin)
		pin_to(0);
	struct rusage r0, r1;
	getrusage(RUSAGE_SELF, &r0);
	double t0 = now();
	for (long i = 0; i < rounds; i++) {
		c->send(0);
		c->recv(1);
	}
	double t = now() - t0;
	getrusage(RUSAGE_SELF, &r1);
	waitpid(pid, NULL, 0);
	printf("%-12s %8.2f us/round trip %8.2f ctx switches/round trip\n", c->name,
	       t / rounds * 1e6, (double)(r1.ru_nvcsw - r0.ru_nvcsw) / rounds);
	fflush(stdout);
}
// ANCHOR_END: lat

static void bandwidth(const char *name, int sockets, long mib)
{
	static char buf[1 << 16];
	int fd[2];
	if (sockets ? socketpair(AF_UNIX, SOCK_STREAM, 0, fd) : pipe(fd))
		exit(1);
	long total = mib << 20;
	pid_t pid = fork();
	if (pid == 0) {
		close(fd[1]);
		for (long got = 0; got < total;) {
			ssize_t n = read(fd[0], buf, sizeof(buf));
			if (n <= 0)
				_exit(1);
			got += n;
		}
		_exit(0);
	}
	close(fd[0]);
	double t0 = now();
	for (long sent = 0; sent < total; sent += sizeof(buf))
		xwrite(fd[1], buf, sizeof(buf));
	waitpid(pid, NULL, 0);
	double t = now() - t0;
	printf("%-12s %8.0f MiB/s\n", name, mib / t);
	close(fd[1]);
}

static void bw_memcpy(long mib)
{
	static char a[1 << 16], b[1 << 16];
	double t0 = now();
	for (long i = 0; i < (mib << 20) / (long)sizeof(a); i++) {
		memcpy(b, a, sizeof(a));
		__asm__ volatile("" : : "r"(a), "r"(b) : "memory");	/* keep the copy */
	}
	printf("%-12s %8.0f MiB/s\n", "memcpy", mib / (now() - t0));
}

int main(int argc, char **argv)
{
	if (argc > 1 && strcmp(argv[1], "bw") == 0) {
		long mib = argc > 2 ? atol(argv[2]) : 2048;
		bandwidth("pipe", 0, mib);
		bandwidth("unix stream", 1, mib);
		bw_memcpy(mib);
		return 0;
	}
	if (argc > 2)
		rounds = atol(argv[2]);
	if (argc > 3)
		pin = strcmp(argv[3], "same") == 0;
	for (size_t i = 0; i < sizeof(chans) / sizeof(chans[0]); i++) {
		/* spinning on one CPU would only measure the scheduler tick */
		if (pin && strcmp(chans[i].name, "shm spin") == 0)
			continue;
		latency(&chans[i]);
	}
	return 0;
}
