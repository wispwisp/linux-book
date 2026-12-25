/* Calls calc(): which version it gets is decided at link time. */
#include <stdio.h>

int calc(int x);

int main(void)
{
	printf("calc(10) = %d\n", calc(10));
	return 0;
}
