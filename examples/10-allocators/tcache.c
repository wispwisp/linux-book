/*
 * tcache: free 20 equal blocks and allocate them again.  The order in
 * which they come back shows which ones were cached per thread (tcache,
 * LIFO) and which went back to the arena bins.  We also decode the
 * "safe-linking" protected next pointer of a cached block.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define N	20
#define SIZE	40		/* request size: chunk of 48 bytes */

int main(void)
{
	void *p[N], *q;
	void *guard;
	static char outbuf[BUFSIZ];

	/* A static stdio buffer, so that printf() does not malloc() its own. */
	setvbuf(stdout, outbuf, _IOFBF, sizeof(outbuf));
	for (int i = 0; i < N; i++)
		p[i] = malloc(SIZE);
	guard = malloc(SIZE);	/* keeps p[N-1] away from the top chunk */

	for (int i = 0; i < N; i++)
		free(p[i]);

	/* p[1] is cached now: its first word is the mangled next pointer. */
	uintptr_t raw = *(volatile uintptr_t *)p[1];
	uintptr_t next = ((uintptr_t)p[1] >> 12) ^ raw;
	printf("p[0]=%p p[1]=%p\n", p[0], p[1]);
	printf("p[1]->next raw=%#lx  revealed=%#lx  %s\n", (unsigned long)raw,
	       (unsigned long)next, next == (uintptr_t)p[0] ? "== p[0]" : "?");

	printf("reuse order:");
	for (int i = 0; i < N; i++) {
		q = malloc(SIZE);
		int idx = -1;
		for (int j = 0; j < N; j++)
			if (p[j] == q)
				idx = j;
		printf(" %d", idx);
	}
	printf("\n");
	free(guard);
	return 0;
}
