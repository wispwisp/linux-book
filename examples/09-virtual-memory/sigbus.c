// SIGBUS vs SIGSEGV: a mapping longer than the file it maps.
// Usage: sigbus <path to a scratch file>
#define _GNU_SOURCE
#include <fcntl.h>
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

static sigjmp_buf env;

static void handler(int sig, siginfo_t *si, void *uc)
{
	(void)uc;
	printf("  %s si_code=%d addr=%p\n", sig == SIGBUS ? "SIGBUS" : "SIGSEGV",
	       si->si_code, si->si_addr);
	siglongjmp(env, 1);
}

static void probe(const char *what, volatile char *addr)
{
	printf("%s:\n", what);
	if (sigsetjmp(env, 1) == 0)
		printf("  ok, byte=%d\n", *addr);
}

int main(int argc, char **argv)
{
	const char *path = argc > 1 ? argv[1] : "sigbus.dat";
	struct sigaction sa;
	int fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0644);
	char *p;

	memset(&sa, 0, sizeof(sa));
	sa.sa_sigaction = handler;
	sa.sa_flags = SA_SIGINFO | SA_NODEFER;
	sigaction(SIGBUS, &sa, NULL);
	sigaction(SIGSEGV, &sa, NULL);

	if (fd < 0 || ftruncate(fd, 100) < 0) {	/* file: 100 bytes */
		perror(path);
		return 1;
	}
	/* reserve 3 pages, map the file over the first 2, free the 3rd:
	 * the page right after the mapping is guaranteed to be a hole */
	p = mmap(NULL, 3 * 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	/* mapping: 2 pages, the file covers only part of the first one */
	p = mmap(p, 2 * 4096, PROT_READ, MAP_SHARED | MAP_FIXED, fd, 0);
	munmap(p + 2 * 4096, 4096);
	probe("offset 50 (inside the file)", p + 50);
	probe("offset 4000 (past EOF, same page)", p + 4000);
	probe("offset 4096 (page past EOF)", p + 4096);
	probe("offset 8192 (past the mapping)", p + 8192);
	munmap(p, 2 * 4096);
	close(fd);
	unlink(path);
	return 0;
}
