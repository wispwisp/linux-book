/* Which copy of libwhere.so did ld.so find? */
#include <stdio.h>

const char *where(void);

int main(void)
{
	printf("libwhere.so from %s\n", where());
	return 0;
}
