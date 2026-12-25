/* A pointer stored in data: an absolute address the linker must fill in. */
#include <stdio.h>

int value = 1;
int *ptr = &value;              /* R_X86_64_64 in the object file */

int main(void)
{
	printf("value at %p, ptr = %p\n", (void *)&value, (void *)ptr);
	return 0;
}
