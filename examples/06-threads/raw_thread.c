// A thread made by hand: clone() with the same sharing flags NPTL uses,
// but without glibc's pthread machinery. The child only uses raw syscalls.
#define _GNU_SOURCE
#include <linux/futex.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

#define STACK_SIZE (64 * 1024)

static int shared_counter = 100;        // ordinary global: one copy for both tasks
static _Atomic unsigned int go;         // parent -> child: "you may exit now"
static _Atomic unsigned int ready;      // child -> parent: "I have printed my ids"
static pid_t child_tid_word;            // written by the kernel (SETTID / CLEARTID)

static long futex(_Atomic unsigned int *uaddr, int op, unsigned int val)
{
	return syscall(SYS_futex, uaddr, op, val, NULL, NULL, 0);
}

static void say(const char *who)
{
	char buf[160];
	int n = snprintf(buf, sizeof(buf), "%-6s getpid()=%ld gettid()=%ld counter=%d\n", who,
			 syscall(SYS_getpid), syscall(SYS_gettid), shared_counter);
	syscall(SYS_write, 1, buf, n);
}

static int child_fn(void *arg)
{
	(void)arg;
	shared_counter++;                    // visible to the parent: CLONE_VM
	say("child");
	atomic_store(&ready, 1);
	futex(&ready, FUTEX_WAKE_PRIVATE, 1);
	while (atomic_load(&go) == 0)
		futex(&go, FUTEX_WAIT_PRIVATE, 0);
	syscall(SYS_exit, 0);                // end only this task, not the group
	return 0;
}

int main(void)
{
	char *stack = mmap(NULL, STACK_SIZE, PROT_READ | PROT_WRITE,
			   MAP_PRIVATE | MAP_ANONYMOUS | MAP_STACK, -1, 0);
	if (stack == MAP_FAILED) {
		perror("mmap");
		return 1;
	}
	int flags = CLONE_VM | CLONE_FS | CLONE_FILES | CLONE_SIGHAND | CLONE_THREAD |
		    CLONE_SYSVSEM | CLONE_PARENT_SETTID | CLONE_CHILD_CLEARTID;
#ifdef NO_THREAD_GROUP
	flags &= ~(CLONE_THREAD | CLONE_SIGHAND);   // shared memory, but a separate process
#endif
	int tid = clone(child_fn, stack + STACK_SIZE, flags, NULL,
			&child_tid_word, NULL, &child_tid_word);
	if (tid == -1) {
		perror("clone");
		return 1;
	}
	while (atomic_load(&ready) == 0)
		futex(&ready, FUTEX_WAIT_PRIVATE, 0);
	say("parent");
	printf("clone() returned %d, child_tid_word=%d\n", tid, child_tid_word);
	fflush(stdout);

	char cmd[192];
	snprintf(cmd, sizeof(cmd), "ls /proc/%d/task; grep Threads /proc/%d/status; "
		 "ps -L -o pid,lwp,nlwp,stat,comm -p %d", getpid(), getpid(), getpid());
	if (system(cmd) != 0)
		return 1;

	atomic_store(&go, 1);
	futex(&go, FUTEX_WAKE_PRIVATE, 1);
	// CLONE_CHILD_CLEARTID: the kernel zeroes the word and does FUTEX_WAKE on exit.
	while (__atomic_load_n(&child_tid_word, __ATOMIC_ACQUIRE) != 0)
		syscall(SYS_futex, &child_tid_word, FUTEX_WAIT, tid, NULL, NULL, 0);
	printf("child exited, child_tid_word=%d\n", child_tid_word);
	return 0;
}
