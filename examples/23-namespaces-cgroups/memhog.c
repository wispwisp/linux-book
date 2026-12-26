/*
 * memhog.c - allocate and touch memory step by step.
 *
 * Every step maps STEP MiB of anonymous memory and writes to each page,
 * so the pages are really allocated and charged to the memory cgroup.
 *
 * Usage: memhog total_mib [step_mib]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

int main(int argc, char *argv[])
{
	long total, step, done = 0;

	if (argc < 2) {
		fprintf(stderr, "usage: %s total_mib [step_mib]\n", argv[0]);
		return 2;
	}
	total = atol(argv[1]);
	step = argc > 2 ? atol(argv[2]) : 16;
	setvbuf(stdout, NULL, _IONBF, 0);

	while (done < total) {
		size_t len = (size_t)step << 20;
		char *p = mmap(NULL, len, PROT_READ | PROT_WRITE,
			       MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);

		if (p == MAP_FAILED) {
			perror("mmap");
			return 1;
		}
		/* Touch every page: page faults allocate and charge them. */
		memset(p, 0xaa, len);
		done += step;
		printf("touched %ld MiB\n", done);
	}
	return 0;
}
