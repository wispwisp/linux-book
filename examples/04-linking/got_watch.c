/*
 * Watch our own GOT: print every R_X86_64_JUMP_SLOT slot of the executable
 * and what it points to, before and after the first call of vec_norm().
 * Build with -Wl,-z,lazy to see lazy binding, without it to see BIND_NOW.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <elf.h>
#include <link.h>
#include <stdio.h>
#include <string.h>
#include "libvec/vec.h"

#define MAX_SLOTS 16

static ElfW(Addr) bias;                 /* load address of the executable */
static const ElfW(Rela) *jmprel;        /* .rela.plt */
static size_t njmprel;
static const ElfW(Sym) *dynsym;
static const char *dynstr;

/* ld.so may or may not have added the load bias to .dynamic entries. */
static ElfW(Addr) fix(ElfW(Addr) a)
{
	return a < bias ? a + bias : a;
}

static int find_main(struct dl_phdr_info *info, size_t size, void *data)
{
	(void)size; (void)data;
	bias = info->dlpi_addr;          /* the first object is the executable */
	for (int i = 0; i < info->dlpi_phnum; i++) {
		if (info->dlpi_phdr[i].p_type != PT_DYNAMIC)
			continue;
		const ElfW(Dyn) *d = (const void *)(bias + info->dlpi_phdr[i].p_vaddr);
		for (; d->d_tag != DT_NULL; d++) {
			switch (d->d_tag) {
			case DT_JMPREL:   jmprel = (const void *)fix(d->d_un.d_ptr); break;
			case DT_PLTRELSZ: njmprel = d->d_un.d_val / sizeof(ElfW(Rela)); break;
			case DT_SYMTAB:   dynsym = (const void *)fix(d->d_un.d_ptr); break;
			case DT_STRTAB:   dynstr = (const void *)fix(d->d_un.d_ptr); break;
			}
		}
	}
	return 1;                        /* stop after the first object */
}

// ANCHOR: show
static void show(const char *when)
{
	void *val[MAX_SLOTS];
	size_t n = njmprel < MAX_SLOTS ? njmprel : MAX_SLOTS;

	/* Read all slots first: printf() below may itself go through the PLT. */
	for (size_t i = 0; i < n; i++)
		val[i] = *(void **)(bias + jmprel[i].r_offset);

	for (size_t i = 0; i < n; i++) {
		const char *name = dynstr + dynsym[ELF64_R_SYM(jmprel[i].r_info)].st_name;
		Dl_info di;
		const char *where = "?";
		if (dladdr(val[i], &di) && di.dli_fname) {
			const char *obj = strrchr(di.dli_fname, '/');
			obj = obj ? obj + 1 : di.dli_fname;
			where = (ElfW(Addr))di.dli_fbase == bias ? "PLT of the executable" : obj;
		}
		printf("%-6s %-18s GOT+%#06lx -> %#014lx  %s\n", when, name,
		       (unsigned long)jmprel[i].r_offset, (unsigned long)val[i], where);
	}
}
// ANCHOR_END: show

int main(void)
{
	double v[] = { 3, 4 };

	dl_iterate_phdr(find_main, NULL);
	show("before");
	printf("vec_norm() = %g\n", vec_norm(v, 2));
	show("after");
	return 0;
}
