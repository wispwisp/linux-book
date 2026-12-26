/* seccomp_actions.c - what the process sees for different filter actions.
 * Each experiment runs in a child, so the parent stays unfiltered.
 * The filter returns ACTION for getppid() and allows everything else.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

static int install(unsigned int action)
{
	struct sock_filter filter[] = {
		BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, arch)),
		BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AUDIT_ARCH_X86_64, 1, 0),
		BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
		BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
		BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_getppid, 0, 1),
		BPF_STMT(BPF_RET | BPF_K, action),
		BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
	};
	struct sock_fprog prog = { .len = 7, .filter = filter };

	if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0))
		return -1;
	return syscall(SYS_seccomp, SECCOMP_SET_MODE_FILTER, 0, &prog);
}

// ANCHOR: handler
static void on_sigsys(int sig, siginfo_t *si, void *uctx)
{
	(void)uctx;
	/* printf is not async-signal-safe; acceptable in a demo that exits. */
	printf("  SIGSYS(%d): si_code=%d (SYS_SECCOMP=%d) si_syscall=%d "
	       "si_arch=0x%x si_errno=%d\n", sig, si->si_code, SYS_SECCOMP,
	       si->si_syscall, si->si_arch, si->si_errno);
	fflush(stdout);
	_exit(0);
}
// ANCHOR_END: handler

static void run(const char *name, unsigned int action, int with_handler)
{
	pid_t pid;
	int status;

	printf("%s (filter returns 0x%08x):\n", name, action);
	fflush(stdout);
	pid = fork();
	if (pid == 0) {
		if (with_handler) {
			struct sigaction sa = { .sa_sigaction = on_sigsys,
						.sa_flags = SA_SIGINFO };
			sigaction(SIGSYS, &sa, NULL);
		}
		if (install(action)) {
			perror("seccomp");
			_exit(2);
		}
		/* Raw syscall: glibc does not cache getppid(). */
		long r = syscall(SYS_getppid);
		printf("  getppid() = %ld, errno = %d (%s)\n", r,
		       r < 0 ? errno : 0, r < 0 ? strerror(errno) : "-");
		fflush(stdout);
		_exit(0);
	}
	waitpid(pid, &status, 0);
	if (WIFSIGNALED(status))
		printf("  child killed by signal %d (%s)%s\n", WTERMSIG(status),
		       strsignal(WTERMSIG(status)),
		       WCOREDUMP(status) ? ", core dumped" : "");
}

int main(void)
{
	run("ALLOW", SECCOMP_RET_ALLOW, 0);
	run("ERRNO|ENOSYS", SECCOMP_RET_ERRNO | ENOSYS, 0);
	run("ERRNO|0xffff", SECCOMP_RET_ERRNO | 0xffff, 0);
	run("TRAP|42", SECCOMP_RET_TRAP | 42, 1);
	run("TRACE without a tracer", SECCOMP_RET_TRACE, 0);
	run("KILL_PROCESS", SECCOMP_RET_KILL_PROCESS, 1);
	return 0;
}
