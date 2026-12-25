/*
 * What the kernel told ld.so and the program at execve(): the auxiliary
 * vector, compared with where things really are in /proc/self/maps.
 */
#include <stdio.h>
#include <string.h>
#include <sys/auxv.h>

int main(void)
{
	// ANCHOR: auxv
	printf("AT_PHDR    %#lx  program headers of the executable\n", getauxval(AT_PHDR));
	printf("AT_PHNUM   %lu\n", getauxval(AT_PHNUM));
	printf("AT_ENTRY   %#lx  entry point of the executable\n", getauxval(AT_ENTRY));
	printf("AT_BASE    %#lx  load address of ld.so\n", getauxval(AT_BASE));
	printf("AT_SYSINFO_EHDR %#lx  vDSO\n", getauxval(AT_SYSINFO_EHDR));
	printf("AT_PAGESZ  %lu\n", getauxval(AT_PAGESZ));
	printf("AT_SECURE  %lu\n", getauxval(AT_SECURE));
	printf("AT_EXECFN  %s\n", (const char *)getauxval(AT_EXECFN));
	printf("main       %p\n", (void *)main);
	// ANCHOR_END: auxv

	/* Print the mappings of the executable, ld.so and the stack. */
	FILE *f = fopen("/proc/self/maps", "r");
	char line[512];
	while (f && fgets(line, sizeof(line), f))
		if (strstr(line, "auxv") || strstr(line, "ld-linux") ||
		    strstr(line, "[stack]") || strstr(line, "[vdso]") || strstr(line, "[heap]"))
			fputs(line, stdout);
	return 0;
}
