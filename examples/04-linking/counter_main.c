/* The executable reads a variable defined in a shared library. */
#include <stdio.h>

extern int counter;
int counter_next(void);

int main(void)
{
	counter_next();
	counter_next();
	printf("counter = %d, &counter = %p\n", counter, (void *)&counter);
	return 0;
}
