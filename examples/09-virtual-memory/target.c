// A process to inspect from the outside: prints its PID and the
// addresses of a written page, a read-only zero page and its code,
// then sleeps until a signal arrives.
#define _GNU_SOURCE
#include <stdio.h>
#include <sys/mman.h>
#include <unistd.h>

int main(void)
{
	char *rw = mmap(NULL, 4096, PROT_READ | PROT_WRITE,
			MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	char *ro = mmap(NULL, 4096, PROT_READ | PROT_WRITE,
			MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	volatile char c;

	rw[0] = 1;		/* private page, writable PTE */
	c = ro[0];		/* zero page, read-only PTE */
	(void)c;
	printf("pid %d\nwritten %p\nzero    %p\ncode    %p\n",
	       getpid(), (void *)rw, (void *)ro, (void *)main);
	fflush(stdout);
	pause();
	return 0;
}
