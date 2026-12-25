/* libsecond.so: defines greet() too and calls it internally. */
#include <stdio.h>

void greet(void)
{
	puts("  greet() from libsecond");
}

void second_calls_greet(void)
{
	greet();                /* goes through libsecond's PLT and GOT */
}

__attribute__((constructor)) static void second_init(void)
{
	puts("constructor of libsecond");
}

__attribute__((destructor)) static void second_fini(void)
{
	puts("destructor of libsecond");
}
