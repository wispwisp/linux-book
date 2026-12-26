/* target.c - a program to put probes into (see bptrace.c, uprobes). */
#include <stdio.h>

__attribute__((noinline)) int step(int i)
{
	return i * i;
}

int main(void)
{
	int sum = 0;

	for (int i = 0; i < 5; i++)
		sum += step(i);
	printf("sum = %d\n", sum);
	return 0;
}
