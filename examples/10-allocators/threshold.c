/*
 * threshold: the dynamic mmap threshold of glibc malloc.  A 200 KiB
 * block is served by mmap() at first; after it is freed the threshold
 * grows, and the same request is served from the heap (brk).
 */
#define _DEFAULT_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static char *heap_start;

static void show(const char *what, void *p)
{
	size_t f = *(size_t *)((uintptr_t)p - sizeof(size_t));
	char *brk_now = sbrk(0);
	int in_heap = (char *)p >= heap_start && (char *)p < brk_now;

	printf("%-28s %p  %-5s heap=%zu KiB\n", what, p,
	       f & 2 ? "mmap" : in_heap ? "heap" : "?",
	       (size_t)(brk_now - heap_start) / 1024);
}

int main(void)
{
	void *small = malloc(16);	/* creates the heap */
	heap_start = (char *)small - 0x10;
	heap_start = (char *)((uintptr_t)heap_start & ~(uintptr_t)0xfff);

	void *a = malloc(200 * 1024);
	show("malloc(200K) #1", a);
	free(a);
	void *b = malloc(200 * 1024);
	show("malloc(200K) #2 after free", b);
	void *c = malloc(1024 * 1024);
	show("malloc(1M)", c);
	free(c);
	void *d = malloc(1024 * 1024);
	show("malloc(1M) after free", d);
	void *e = malloc(64 * 1024 * 1024);
	show("malloc(64M)", e);
	free(e);
	void *f = malloc(64 * 1024 * 1024);
	show("malloc(64M) after free", f);
	free(f);
	free(d);
	free(b);
	free(small);
	return 0;
}
