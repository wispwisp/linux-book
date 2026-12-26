/* seccomp_run.c - run a command under a hand-written seccomp-bpf filter.
 *   seccomp_run [--no-nnp] CMD [ARGS...]
 * The filter denies uname() with EPERM and IPv4/IPv6 sockets with EACCES,
 * kills the process for a foreign ABI, and allows everything else.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <unistd.h>

/* Offsets of the fields of struct seccomp_data the filter reads. */
#define NR_OFF    offsetof(struct seccomp_data, nr)
#define ARCH_OFF  offsetof(struct seccomp_data, arch)
#define ARG0_OFF  offsetof(struct seccomp_data, args[0])	/* low half on LE */

#define X32_SYSCALL_BIT 0x40000000

int main(int argc, char **argv)
{
	int nnp = 1;

	if (argc > 1 && strcmp(argv[1], "--no-nnp") == 0) {
		nnp = 0;
		argv++;
		argc--;
	}
	if (argc < 2) {
		fprintf(stderr, "usage: seccomp_run [--no-nnp] CMD [ARGS...]\n");
		return 2;
	}

	// ANCHOR: filter
	struct sock_filter filter[] = {
		/* [0] A = arch; a filter for x86-64 must not see i386/x32 calls */
		BPF_STMT(BPF_LD | BPF_W | BPF_ABS, ARCH_OFF),
		BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AUDIT_ARCH_X86_64, 1, 0),
		BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
		/* [3] A = syscall number; x32 numbers have bit 30 set */
		BPF_STMT(BPF_LD | BPF_W | BPF_ABS, NR_OFF),
		BPF_JUMP(BPF_JMP | BPF_JGE | BPF_K, X32_SYSCALL_BIT, 0, 1),
		BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
		/* [6] uname() -> EPERM */
		BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_uname, 0, 1),
		BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM),
		/* [8] socket(AF_INET or AF_INET6, ...) -> EACCES */
		BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_socket, 0, 4),
		BPF_STMT(BPF_LD | BPF_W | BPF_ABS, ARG0_OFF),
		BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AF_INET, 1, 0),
		BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AF_INET6, 0, 1),
		BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EACCES),
		/* [13] everything else */
		BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
	};
	struct sock_fprog prog = {
		.len = sizeof(filter) / sizeof(filter[0]),
		.filter = filter,
	};
	// ANCHOR_END: filter

	// ANCHOR: install
	if (nnp && prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0) {
		perror("prctl(PR_SET_NO_NEW_PRIVS)");
		return 1;
	}
	if (syscall(SYS_seccomp, SECCOMP_SET_MODE_FILTER, 0, &prog) != 0) {
		perror("seccomp(SECCOMP_SET_MODE_FILTER)");
		return 1;
	}
	execvp(argv[1], argv + 1);
	// ANCHOR_END: install
	perror("execvp");
	return 127;
}
