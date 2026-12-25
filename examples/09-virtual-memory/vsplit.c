// Split virtual addresses into x86-64 page table indices (4-level paging).
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

static int global_var;

static void split(const char *name, uintptr_t a)
{
	printf("%-8s 0x%016lx  pgd=%3lu pud=%3lu pmd=%3lu pte=%3lu off=0x%03lx\n",
	       name, (unsigned long)a,
	       (unsigned long)(a >> 39) & 511,	/* bits 47..39 */
	       (unsigned long)(a >> 30) & 511,	/* bits 38..30 */
	       (unsigned long)(a >> 21) & 511,	/* bits 29..21 */
	       (unsigned long)(a >> 12) & 511,	/* bits 20..12 */
	       (unsigned long)a & 0xfff);	/* bits 11..0  */
}

int main(int argc, char **argv)
{
	int local_var;
	void *heap = malloc(16);

	if (argc > 1) {
		for (int i = 1; i < argc; i++)
			split(argv[i], strtoul(argv[i], NULL, 0));
		return 0;
	}
	split("main", (uintptr_t)main);
	split("global", (uintptr_t)&global_var);
	split("heap", (uintptr_t)heap);
	split("stack", (uintptr_t)&local_var);
	free(heap);
	return 0;
}
