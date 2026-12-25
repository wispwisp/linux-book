// vdso_dump.c - find the vDSO via the auxiliary vector and save it to a file.
// Usage: vdso_dump OUTFILE
#include <elf.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/auxv.h>

int main(int argc, char **argv)
{
	if (argc != 2) {
		fprintf(stderr, "usage: %s OUTFILE\n", argv[0]);
		return 2;
	}

	// ANCHOR: find
	// The kernel passes the vDSO base address to every process in auxv.
	unsigned long base = getauxval(AT_SYSINFO_EHDR);
	if (!base) {
		fprintf(stderr, "no AT_SYSINFO_EHDR: vDSO disabled?\n");
		return 1;
	}

	// The size is taken from /proc/self/maps: the [vdso] line.
	unsigned long start = 0, end = 0;
	char line[256];
	FILE *maps = fopen("/proc/self/maps", "r");
	while (maps && fgets(line, sizeof(line), maps))
		if (strstr(line, "[vdso]"))
			sscanf(line, "%lx-%lx", &start, &end);
	if (maps)
		fclose(maps);
	// ANCHOR_END: find

	if (start != base) {
		fprintf(stderr, "auxv %#lx != maps %#lx\n", base, start);
		return 1;
	}

	const Elf64_Ehdr *eh = (const Elf64_Ehdr *)base;
	if (memcmp(eh->e_ident, ELFMAG, SELFMAG) != 0) {
		fprintf(stderr, "no ELF magic at %#lx\n", base);
		return 1;
	}

	FILE *out = fopen(argv[1], "w");
	if (!out || fwrite((void *)base, 1, end - start, out) != end - start) {
		perror(argv[1]);
		return 1;
	}
	fclose(out);
	printf("vDSO at %#lx, %lu bytes, saved to %s\n", base, end - start, argv[1]);
	return 0;
}
