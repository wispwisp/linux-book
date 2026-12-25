// Walk the initial stack the kernel built for this process:
// argc, argv[], envp[], auxv[] and the strings above them.
#include <elf.h>
#include <stdio.h>
#include <string.h>
#include <sys/auxv.h>

static const char *at_name(unsigned long type)
{
	switch (type) {
	case AT_SYSINFO_EHDR:	return "AT_SYSINFO_EHDR";
	case AT_MINSIGSTKSZ:	return "AT_MINSIGSTKSZ";
	case AT_HWCAP:		return "AT_HWCAP";
	case AT_PAGESZ:		return "AT_PAGESZ";
	case AT_CLKTCK:		return "AT_CLKTCK";
	case AT_PHDR:		return "AT_PHDR";
	case AT_PHENT:		return "AT_PHENT";
	case AT_PHNUM:		return "AT_PHNUM";
	case AT_BASE:		return "AT_BASE";
	case AT_FLAGS:		return "AT_FLAGS";
	case AT_ENTRY:		return "AT_ENTRY";
	case AT_UID:		return "AT_UID";
	case AT_EUID:		return "AT_EUID";
	case AT_GID:		return "AT_GID";
	case AT_EGID:		return "AT_EGID";
	case AT_SECURE:		return "AT_SECURE";
	case AT_RANDOM:		return "AT_RANDOM";
	case AT_HWCAP2:		return "AT_HWCAP2";
	case AT_EXECFN:		return "AT_EXECFN";
	case AT_PLATFORM:	return "AT_PLATFORM";
	case 27:		return "AT_RSEQ_FEATURE_SIZE";
	case 28:		return "AT_RSEQ_ALIGN";
	case 29:		return "AT_HWCAP3";
	case 30:		return "AT_HWCAP4";
	case AT_NULL:		return "AT_NULL";
	default:		return "?";
	}
}

int main(int argc, char **argv, char **envp)
{
	/* argv points into the initial stack; argc sits right below it */
	long *sp = (long *)argv - 1;

	printf("stack pointer at _start: %p\n", (void *)sp);
	printf("%p  argc = %ld\n", (void *)sp, *sp);
	for (int i = 0; i <= argc; i++)
		printf("%p  argv[%d] = %p %s%s%s\n", (void *)&argv[i], i,
		       (void *)argv[i], argv[i] ? "\"" : "",
		       argv[i] ? argv[i] : "(NULL)", argv[i] ? "\"" : "");

	char **e = envp;
	for (; *e; e++)
		printf("%p  envp    = %p \"%s\"\n", (void *)e, (void *)*e, *e);
	printf("%p  envp    = (NULL)\n", (void *)e);

	/* auxv follows the NULL that terminates envp */
	Elf64_auxv_t *av = (Elf64_auxv_t *)(e + 1);
	for (;; av++) {
		printf("%p  %-20s 0x%lx", (void *)av, at_name(av->a_type),
		       (unsigned long)av->a_un.a_val);
		if (av->a_type == AT_EXECFN || av->a_type == AT_PLATFORM)
			printf(" \"%s\"", (char *)av->a_un.a_val);
		printf("\n");
		if (av->a_type == AT_NULL)
			break;
	}

	unsigned char *rnd = (unsigned char *)getauxval(AT_RANDOM);
	printf("AT_RANDOM bytes:");
	for (int i = 0; i < 16; i++)
		printf(" %02x", rnd[i]);
	printf("\n");

	/* the [stack] mapping, for comparison */
	FILE *f = fopen("/proc/self/maps", "r");
	char line[256];
	while (f && fgets(line, sizeof(line), f))
		if (strstr(line, "[stack]"))
			printf("maps: %s", line);
	if (f)
		fclose(f);
	return 0;
}
