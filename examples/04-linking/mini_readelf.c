/*
 * A tiny readelf: map an ELF64 file and walk its header, program headers
 * and section headers using only the structures from <elf.h>.
 */
#include <elf.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

static const char *ptype(Elf64_Word t)
{
	switch (t) {
	case PT_LOAD:         return "LOAD";
	case PT_DYNAMIC:      return "DYNAMIC";
	case PT_INTERP:       return "INTERP";
	case PT_NOTE:         return "NOTE";
	case PT_PHDR:         return "PHDR";
	case PT_TLS:          return "TLS";
	case PT_GNU_EH_FRAME: return "GNU_EH_FRAME";
	case PT_GNU_STACK:    return "GNU_STACK";
	case PT_GNU_RELRO:    return "GNU_RELRO";
	case PT_GNU_PROPERTY: return "GNU_PROPERTY";
	default:              return "?";
	}
}

int main(int argc, char **argv)
{
	if (argc != 2) {
		fprintf(stderr, "usage: %s ELF-FILE\n", argv[0]);
		return 2;
	}
	int fd = open(argv[1], O_RDONLY);
	struct stat st;
	if (fd < 0 || fstat(fd, &st) < 0) {
		perror(argv[1]);
		return 1;
	}
	// ANCHOR: header
	/* The whole file is just bytes: map it and overlay the structures. */
	const unsigned char *base = mmap(NULL, st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
	if (base == MAP_FAILED) {
		perror("mmap");
		return 1;
	}
	const Elf64_Ehdr *eh = (const Elf64_Ehdr *)base;
	if (memcmp(eh->e_ident, ELFMAG, SELFMAG) != 0 || eh->e_ident[EI_CLASS] != ELFCLASS64) {
		fprintf(stderr, "%s: not an ELF64 file\n", argv[1]);
		return 1;
	}
	printf("type %u, machine %u, entry %#lx\n", eh->e_type, eh->e_machine,
	       (unsigned long)eh->e_entry);
	printf("%u program headers at %#lx, %u section headers at %#lx\n",
	       eh->e_phnum, (unsigned long)eh->e_phoff,
	       eh->e_shnum, (unsigned long)eh->e_shoff);
	// ANCHOR_END: header

	// ANCHOR: phdrs
	/* Segments: what the kernel and ld.so look at. */
	const Elf64_Phdr *ph = (const Elf64_Phdr *)(base + eh->e_phoff);
	for (int i = 0; i < eh->e_phnum; i++)
		printf("  %-12s off 0x%06lx vaddr 0x%06lx filesz 0x%05lx memsz 0x%05lx %c%c%c\n",
		       ptype(ph[i].p_type), (unsigned long)ph[i].p_offset,
		       (unsigned long)ph[i].p_vaddr, (unsigned long)ph[i].p_filesz,
		       (unsigned long)ph[i].p_memsz,
		       ph[i].p_flags & PF_R ? 'R' : ' ', ph[i].p_flags & PF_W ? 'W' : ' ',
		       ph[i].p_flags & PF_X ? 'X' : ' ');
	// ANCHOR_END: phdrs

	// ANCHOR: shdrs
	/* Sections: what the linker looks at. Names live in .shstrtab. */
	const Elf64_Shdr *sh = (const Elf64_Shdr *)(base + eh->e_shoff);
	const char *names = (const char *)(base + sh[eh->e_shstrndx].sh_offset);
	for (int i = 1; i < eh->e_shnum; i++)
		printf("  [%2d] %-20s addr 0x%06lx size 0x%04lx\n", i, names + sh[i].sh_name,
		       (unsigned long)sh[i].sh_addr, (unsigned long)sh[i].sh_size);
	// ANCHOR_END: shdrs
	return 0;
}
