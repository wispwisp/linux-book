// Where things live in the address space: print addresses of typical
// objects, then the process's own /proc/self/maps.
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <unistd.h>

#ifndef PR_SET_VMA
#define PR_SET_VMA		0x53564d41
#define PR_SET_VMA_ANON_NAME	0
#endif

int data_var = 42;		/* .data */
int bss_var;			/* .bss */
const char ro_str[] = "ro";	/* .rodata */

int main(void)
{
	int stack_var;
	char *small = malloc(64);		/* brk heap */
	char *big = malloc(1 << 20);		/* glibc: mmap above 128 KiB */
	char *anon = mmap(NULL, 3 * 4096, PROT_READ | PROT_WRITE,
			  MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);

	/* give the anonymous mapping a name visible in maps */
	prctl(PR_SET_VMA, PR_SET_VMA_ANON_NAME, anon, 3 * 4096, "demo");

	printf("main     %p\n", (void *)main);
	printf("ro_str   %p\n", (void *)ro_str);
	printf("data_var %p\n", (void *)&data_var);
	printf("bss_var  %p\n", (void *)&bss_var);
	printf("small    %p\n", (void *)small);
	printf("big      %p\n", (void *)big);
	printf("anon     %p\n", (void *)anon);
	printf("printf   %p\n", (void *)printf);
	printf("stack    %p\n", (void *)&stack_var);
	printf("brk      %p\n", sbrk(0));
	fflush(stdout);

	FILE *f = fopen("/proc/self/maps", "r");
	int c;
	while ((c = fgetc(f)) != EOF)
		putchar(c);
	fclose(f);
	return 0;
}
