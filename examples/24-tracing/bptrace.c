/*
 * bptrace.c - a breakpoint probe in user space, the way uprobes work:
 * write int3 (0xcc) over the first byte of an instruction, catch the trap,
 * report the hit, execute the original instruction and re-arm.
 *
 * Usage: bptrace OFFSET PROG [ARGS...]
 *   OFFSET - address of the probed function in the ELF file (from nm),
 *            relative to the start of the executable mapping.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ptrace.h>
#include <sys/user.h>
#include <sys/wait.h>
#include <unistd.h>

static void die(const char *what)
{
	perror(what);
	exit(1);
}

/* Find where the executable is mapped: the mapping with file offset 0. */
static unsigned long load_base(pid_t pid)
{
	char path[64], exe[4096], line[4096 + 128];
	unsigned long start, off;
	ssize_t n;
	FILE *f;

	snprintf(path, sizeof(path), "/proc/%d/exe", pid);
	n = readlink(path, exe, sizeof(exe) - 1);
	if (n < 0)
		die("readlink");
	exe[n] = '\0';
	snprintf(path, sizeof(path), "/proc/%d/maps", pid);
	f = fopen(path, "r");
	if (!f)
		die("maps");
	while (fgets(line, sizeof(line), f)) {
		line[strcspn(line, "\n")] = '\0';
		if (sscanf(line, "%lx-%*x %*s %lx", &start, &off) == 2 &&
		    off == 0 && strstr(line, exe)) {
			fclose(f);
			return start;
		}
	}
	fclose(f);
	fprintf(stderr, "executable mapping not found\n");
	exit(1);
}

// ANCHOR: arm
static long orig;		/* the word that was under the breakpoint */

static void arm(pid_t pid, unsigned long addr)
{
	errno = 0;
	orig = ptrace(PTRACE_PEEKTEXT, pid, (void *)addr, NULL);
	if (errno)
		die("PEEKTEXT");
	long patched = (orig & ~0xffL) | 0xcc;	/* int3 in the low byte */
	if (ptrace(PTRACE_POKETEXT, pid, (void *)addr, (void *)patched))
		die("POKETEXT");
}
// ANCHOR_END: arm

int main(int argc, char **argv)
{
	unsigned long offset, addr;
	int status, hits = 0;
	pid_t pid;

	if (argc < 3) {
		fprintf(stderr, "usage: %s OFFSET PROG [ARGS...]\n", argv[0]);
		return 2;
	}
	offset = strtoul(argv[1], NULL, 0);
	setvbuf(stdout, NULL, _IONBF, 0);	/* keep order with the target */

	pid = fork();
	if (pid == 0) {
		ptrace(PTRACE_TRACEME, 0, NULL, NULL);
		execvp(argv[2], argv + 2);	/* stops with SIGTRAP after exec */
		_exit(127);
	}
	if (waitpid(pid, &status, 0) < 0 || !WIFSTOPPED(status))
		die("exec");
	ptrace(PTRACE_SETOPTIONS, pid, NULL, (void *)PTRACE_O_EXITKILL);

	addr = load_base(pid) + offset;
	arm(pid, addr);
	printf("probe at %#lx (base + %#lx), original byte 0x%02lx\n",
	       addr, offset, orig & 0xff);

// ANCHOR: loop
	for (;;) {
		struct user_regs_struct regs;

		ptrace(PTRACE_CONT, pid, NULL, NULL);
		if (waitpid(pid, &status, 0) < 0)
			die("waitpid");
		if (WIFEXITED(status))
			break;
		if (!WIFSTOPPED(status) || WSTOPSIG(status) != SIGTRAP)
			continue;	/* a real tracer would forward the signal */
		ptrace(PTRACE_GETREGS, pid, NULL, &regs);
		if (regs.rip - 1 != addr)
			continue;
		/* The trap happened after int3: rip points one byte past it. */
		printf("hit %d: rip=%#llx rdi=%lld\n", ++hits, regs.rip - 1, regs.rdi);

		/* Put the original instruction back and execute it alone. */
		ptrace(PTRACE_POKETEXT, pid, (void *)addr, (void *)orig);
		regs.rip = addr;
		ptrace(PTRACE_SETREGS, pid, NULL, &regs);
		ptrace(PTRACE_SINGLESTEP, pid, NULL, NULL);
		waitpid(pid, &status, 0);
		if (WIFEXITED(status))
			break;
		arm(pid, addr);		/* re-insert the breakpoint */
	}
// ANCHOR_END: loop
	printf("target exited with %d, %d hits\n", WEXITSTATUS(status), hits);
	return 0;
}
