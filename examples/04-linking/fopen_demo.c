/* fopen() opens the file inside libc: no PLT call to open(), nothing to intercept. */
#include <stdio.h>

int main(void)
{
	char buf[128];
	FILE *f = fopen("/etc/debian_version", "r");

	if (f && fgets(buf, sizeof(buf), f))
		fputs(buf, stdout);
	return 0;
}
