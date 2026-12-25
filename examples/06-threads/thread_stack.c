// Where NPTL puts a new thread: its stack mapping, guard page, struct pthread
// and the fs base, compared with what /proc/self/maps and smaps show.
#define _GNU_SOURCE
#include <asm/prctl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

static void print_vma(unsigned long addr)
{
	// Find the VMA containing addr in /proc/self/smaps and print it with VmFlags.
	FILE *f = fopen("/proc/self/smaps", "r");
	char line[512];
	int in = 0;
	while (f && fgets(line, sizeof(line), f)) {
		unsigned long lo, hi;
		if (sscanf(line, "%lx-%lx ", &lo, &hi) == 2) {     // a VMA header line
			in = (addr >= lo && addr < hi);
			if (in)
				printf("  maps:    %s", line);
		} else if (in && strncmp(line, "VmFlags:", 8) == 0) {
			printf("  smaps:   %s", line);
		}
	}
	if (f)
		fclose(f);
}

static void *worker(void *arg)
{
	(void)arg;
	pthread_attr_t a;
	void *stackaddr;
	size_t stacksize, guardsize;
	unsigned long fsbase;
	int local;

	pthread_getattr_np(pthread_self(), &a);
	pthread_attr_getstack(&a, &stackaddr, &stacksize);
	pthread_attr_getguardsize(&a, &guardsize);
	syscall(SYS_arch_prctl, ARCH_GET_FS, &fsbase);

	printf("thread tid=%d\n", gettid());
	printf("  stack:   %p - %p (%zu KiB), guard %zu bytes below\n", stackaddr,
	       (char *)stackaddr + stacksize, stacksize / 1024, guardsize);
	printf("  &local:  %p\n", (void *)&local);
	printf("  pthread_self() = %#lx, fs base = %#lx\n", (unsigned long)pthread_self(), fsbase);
	print_vma((unsigned long)&local);
	pthread_attr_destroy(&a);
	return NULL;
}

int main(void)
{
	pthread_t t;
	pthread_create(&t, NULL, worker, NULL);
	pthread_join(t, NULL);
	return 0;
}
