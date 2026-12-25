/* libfirst.so: defines greet(), has a constructor and a destructor. */
#include <stdio.h>

void greet(void)
{
	puts("  greet() from libfirst");
}

__attribute__((constructor)) static void first_init(void)
{
	puts("constructor of libfirst");
}

__attribute__((destructor)) static void first_fini(void)
{
	puts("destructor of libfirst");
}
