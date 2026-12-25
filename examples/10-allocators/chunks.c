/*
 * chunks: show how glibc malloc turns a request size into a chunk.
 * For each request we print the user pointer, the size field that sits
 * just before it (with the A/M/P flag bits) and malloc_usable_size().
 */
#include <malloc.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

// ANCHOR: field
/* The size field of a chunk lives one word before the user pointer. */
static size_t chunk_field(void *p)
{
	return *(size_t *)((uintptr_t)p - sizeof(size_t));
}
// ANCHOR_END: field

int main(void)
{
	static const size_t req[] = { 0, 1, 24, 25, 40, 41, 100, 1000, 300000 };
	void *prev = NULL;

	printf("%-7s %-14s %-8s %-5s %-7s %s\n",
	       "request", "pointer", "chunk", "flags", "usable", "step");
	for (size_t i = 0; i < sizeof(req) / sizeof(req[0]); i++) {
		void *p = malloc(req[i]);
		size_t f = chunk_field(p);
		char flags[4] = {
			f & 4 ? 'A' : '-',	/* NON_MAIN_ARENA */
			f & 2 ? 'M' : '-',	/* IS_MMAPPED */
			f & 1 ? 'P' : '-',	/* PREV_INUSE */
			0
		};

		printf("%-7zu %-14p %-8zu %-5s %-7zu ", req[i], p, f & ~(size_t)7,
		       flags, malloc_usable_size(p));
		if (prev && !(f & 2))
			printf("%td", (char *)p - (char *)prev);
		printf("\n");
		if (!(f & 2))
			prev = p;
	}
	return 0;
}
