// seccomp_filter.c - a tiny seccomp-bpf filter on the system call path:
// getppid() fails with EPERM, everything else is allowed.
#include <errno.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <unistd.h>

int main(void)
{
	// ANCHOR: filter
	struct sock_filter code[] = {
		// A = seccomp_data.arch; foreign ABI -> kill the process
		BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, arch)),
		BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AUDIT_ARCH_X86_64, 1, 0),
		BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
		// A = seccomp_data.nr; getppid -> errno EPERM
		BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(struct seccomp_data, nr)),
		BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_getppid, 0, 1),
		BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM),
		BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
	};
	struct sock_fprog prog = {
		.len = sizeof(code) / sizeof(code[0]),
		.filter = code,
	};

	printf("before: getppid() = %ld\n", syscall(SYS_getppid));

	// Without CAP_SYS_ADMIN a filter requires no_new_privs (see chapter 22).
	if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) ||
	    prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &prog)) {
		perror("prctl");
		return 1;
	}

	errno = 0;
	long r = syscall(SYS_getppid);
	printf("after:  getppid() = %ld, errno = %d (%s)\n", r, errno, strerror(errno));
	printf("after:  getpid()  = %ld\n", syscall(SYS_getpid));
	// ANCHOR_END: filter
	return !(r == -1 && errno == EPERM);
}
