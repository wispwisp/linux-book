// Calls get_counter() from tls_lib.c; used to show linker TLS relaxation.
#include <stdio.h>

int get_counter(void);

int main(void)
{
	printf("lib_counter = %d\n", get_counter());
	return 0;
}
