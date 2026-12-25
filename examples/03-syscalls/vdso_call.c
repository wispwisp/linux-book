// vdso_call.c - look up __vdso_clock_gettime in the vDSO ELF image by hand
// and call it directly, bypassing libc.
#include <elf.h>
#include <stdio.h>
#include <string.h>
#include <sys/auxv.h>
#include <time.h>

typedef int (*clock_gettime_fn)(clockid_t, struct timespec *);

// ANCHOR: lookup
static void *vdso_sym(const char *name)
{
	char *base = (char *)getauxval(AT_SYSINFO_EHDR);
	Elf64_Ehdr *eh = (Elf64_Ehdr *)base;
	Elf64_Shdr *sh = (Elf64_Shdr *)(base + eh->e_shoff);

	for (int i = 0; i < eh->e_shnum; i++) {
		if (sh[i].sh_type != SHT_DYNSYM)
			continue;
		Elf64_Sym *sym = (Elf64_Sym *)(base + sh[i].sh_offset);
		const char *str = base + sh[sh[i].sh_link].sh_offset;
		size_t count = sh[i].sh_size / sizeof(Elf64_Sym);

		for (size_t k = 0; k < count; k++)
			if (strcmp(str + sym[k].st_name, name) == 0)
				return base + sym[k].st_value; // vDSO is linked at 0
	}
	return NULL;
}
// ANCHOR_END: lookup

int main(void)
{
	clock_gettime_fn fn = (clock_gettime_fn)vdso_sym("__vdso_clock_gettime");
	struct timespec a, b;

	if (!fn) {
		fprintf(stderr, "__vdso_clock_gettime not found\n");
		return 1;
	}
	fn(CLOCK_MONOTONIC, &a);
	clock_gettime(CLOCK_MONOTONIC, &b);
	printf("__vdso_clock_gettime at %p\n", (void *)fn);
	printf("vDSO : %ld.%09ld\n", a.tv_sec, a.tv_nsec);
	printf("libc : %ld.%09ld\n", b.tv_sec, b.tv_nsec);
	// both clocks are the same; b was read later
	return !(b.tv_sec > a.tv_sec || (b.tv_sec == a.tv_sec && b.tv_nsec >= a.tv_nsec));
}
