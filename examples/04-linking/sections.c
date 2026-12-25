/* Where different kinds of C objects end up in an ELF file. */
#include <stdio.h>

// ANCHOR: objects
int initialized = 42;            /* .data   */
int zeroed;                      /* .bss    */
const int answer = 7;            /* .rodata */
static int file_local = 1;       /* .data, local symbol */
extern int defined_elsewhere;    /* undefined: not in this file */
__thread int per_thread = 5;     /* .tdata  */

int sum(int a, int b)            /* .text   */
{
	static int calls;        /* .bss, local symbol "calls.0" */
	calls++;
	file_local += calls;
	return a + b + file_local;
}

__attribute__((weak)) void hook(void)
{
}
// ANCHOR_END: objects

int main(void)
{
	hook();
	printf("%d %d %d %d\n", sum(initialized, zeroed), answer, per_thread,
	       defined_elsewhere);
	return 0;
}
