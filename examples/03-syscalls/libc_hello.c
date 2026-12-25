// libc_hello.c - the same "hello" as nolibc_hello.c, but through stdio.
// Built statically for comparison: build/libc_hello_static.
#include <stdio.h>

int main(void)
{
	printf("hello with libc\n");
	return 0;
}
