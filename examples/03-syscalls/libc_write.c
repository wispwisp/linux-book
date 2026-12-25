// libc_write.c - one write() through glibc, to be inspected with gdb.
#include <unistd.h>

int main(void)
{
	return write(1, "hello\n", 6) == 6 ? 0 : 1;
}
