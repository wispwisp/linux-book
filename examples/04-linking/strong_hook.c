/* A strong definition of hook(): overrides the weak one in sections.c. */
#include <stdio.h>

void hook(void)
{
	puts("strong hook called");
}
