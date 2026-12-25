/* memfd: an anonymous tmpfs file with seals.
 * After F_SEAL_WRITE | F_SEAL_SHRINK | F_SEAL_GROW the receiver of this
 * descriptor can trust that the contents will never change.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

static void try(const char *what, int ok)
{
	printf("%-34s %s\n", what, ok ? "ok" : strerror(errno));
}

int main(void)
{
	char link[256], path[64];
	// ANCHOR: seal
	int fd = memfd_create("demo", MFD_CLOEXEC | MFD_ALLOW_SEALING);
	if (fd < 0 || write(fd, "frozen data", 11) != 11) {
		perror("memfd");
		return 1;
	}
	snprintf(path, sizeof(path), "/proc/self/fd/%d", fd);
	ssize_t l = readlink(path, link, sizeof(link) - 1);
	link[l > 0 ? l : 0] = '\0';
	printf("fd %d -> %s\n", fd, link);

	try("F_ADD_SEALS write|shrink|grow|seal",
	    fcntl(fd, F_ADD_SEALS, F_SEAL_WRITE | F_SEAL_SHRINK | F_SEAL_GROW |
				   F_SEAL_SEAL) == 0);
	printf("F_GET_SEALS = %#x\n", fcntl(fd, F_GET_SEALS));
	try("write()", pwrite(fd, "X", 1, 0) == 1);
	try("ftruncate(0)", ftruncate(fd, 0) == 0);
	try("ftruncate(1 MiB)", ftruncate(fd, 1 << 20) == 0);
	try("mmap(PROT_WRITE, MAP_SHARED)",
	    mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0) != MAP_FAILED);
	char *r = mmap(NULL, 4096, PROT_READ, MAP_SHARED, fd, 0);
	try("mmap(PROT_READ, MAP_SHARED)", r != MAP_FAILED);
	try("F_ADD_SEALS exec", fcntl(fd, F_ADD_SEALS, F_SEAL_EXEC) == 0);
	// ANCHOR_END: seal
	if (r != MAP_FAILED)
		printf("contents: \"%.11s\"\n", r);
	return 0;
}
