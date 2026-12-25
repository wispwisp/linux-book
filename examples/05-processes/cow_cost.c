// Measure what fork() costs and when memory is really copied.
// Usage: cow_cost [MiB]  (default 256)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/wait.h>

static long minflt(void)
{
	struct rusage ru;
	getrusage(RUSAGE_SELF, &ru);
	return ru.ru_minflt;
}

static double now_us(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1e6 + ts.tv_nsec / 1e3;
}

/* Touch one byte in every page; return the number of minor faults taken. */
static long touch(volatile char *p, size_t len, long page, int write)
{
	long before = minflt();
	unsigned long sum = 0;
	for (size_t off = 0; off < len; off += page) {
		if (write)
			p[off] = (char)off;	/* a pure store, no load */
		else
			sum += p[off];
	}
	(void)sum;
	return minflt() - before;
}

int main(int argc, char **argv)
{
	size_t mib = argc > 1 ? strtoul(argv[1], NULL, 0) : 256;
	size_t len = mib << 20;
	long page = sysconf(_SC_PAGESIZE);

	char *buf = mmap(NULL, len, PROT_READ | PROT_WRITE,
			 MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (buf == MAP_FAILED) {
		perror("mmap");
		return 1;
	}
	madvise(buf, len, MADV_NOHUGEPAGE);	/* count 4 KiB pages */
	long first = touch(buf, len, page, 1);
	printf("%zu MiB = %zu pages, first touch: %ld faults\n",
	       mib, len / page, first);
	fflush(stdout);	/* do not duplicate the buffer in the child */

	double t0 = now_us();
	pid_t pid = fork();
	if (pid == 0) {
		double t1 = now_us();
		long rd = touch(buf, len, page, 0);
		double t2 = now_us();
		long wr = touch(buf, len, page, 1);
		double t3 = now_us();
		printf("child:  fork() took %.0f us\n", t1 - t0);
		printf("child:  read  all pages: %7ld faults %8.0f us\n", rd, t2 - t1);
		printf("child:  write all pages: %7ld faults %8.0f us\n", wr, t3 - t2);
		fflush(stdout);	/* _exit() does not flush stdio buffers */
		_exit(0);
	}
	waitpid(pid, NULL, 0);

	/* The child is gone: our pages are exclusive again, but their PTEs
	 * are still write-protected, so the first write still faults. */
	double t4 = now_us();
	long again = touch(buf, len, page, 1);
	double t5 = now_us();
	printf("parent: write after child exit: %7ld faults %8.0f us\n",
	       again, t5 - t4);
	long more = touch(buf, len, page, 1);
	printf("parent: write once more:        %7ld faults\n", more);
	return 0;
}
