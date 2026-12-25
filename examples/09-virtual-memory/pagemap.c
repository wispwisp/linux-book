// Read /proc/self/pagemap: what the page table says about one page in
// different situations (not touched, zero page, private page, after fork,
// file page, soft-dirty tracking).
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#define PAGE 4096UL

/* Bits of a pagemap entry, see Documentation/admin-guide/mm/pagemap.rst */
#define PM_PFN_MASK	((1ULL << 55) - 1)
#define PM_SOFT_DIRTY	(1ULL << 55)
#define PM_EXCLUSIVE	(1ULL << 56)
#define PM_FILE		(1ULL << 61)
#define PM_SWAP		(1ULL << 62)
#define PM_PRESENT	(1ULL << 63)

static void show(const char *what, const void *addr)
{
	uint64_t e = 0;
	int fd = open("/proc/self/pagemap", O_RDONLY);

	/* one 64-bit entry per virtual page */
	if (pread(fd, &e, sizeof(e), (uintptr_t)addr / PAGE * sizeof(e)) != sizeof(e))
		perror("pagemap");
	close(fd);
	printf("%-28s %016llx %s%s%s%s%s pfn=%llx\n", what, (unsigned long long)e,
	       e & PM_PRESENT ? "present " : "        ",
	       e & PM_SWAP ? "swap " : "",
	       e & PM_FILE ? "file/shared " : "",
	       e & PM_EXCLUSIVE ? "exclusive " : "",
	       e & PM_SOFT_DIRTY ? "soft-dirty" : "",
	       (unsigned long long)(e & PM_PFN_MASK));
}

static void clear_soft_dirty(void)
{
	int fd = open("/proc/self/clear_refs", O_WRONLY);

	if (fd < 0 || write(fd, "4", 1) != 1)	/* 4: clear soft-dirty bits */
		perror("clear_refs");
	close(fd);
}

int main(void)
{
	volatile char *a = mmap(NULL, PAGE, PROT_READ | PROT_WRITE,
				MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	char c;

	show("anon, untouched", (void *)a);
	c = a[0];
	show("anon, after read", (void *)a);
	a[0] = c + 1;
	show("anon, after write", (void *)a);

	fflush(stdout);
	if (fork() == 0) {
		show("child: after fork", (void *)a);
		a[0] = 2;
		show("child: after write (COW)", (void *)a);
		fflush(stdout);
		_exit(0);
	}
	wait(NULL);
	show("parent: child has exited", (void *)a);

	show("libc code (printf)", (void *)printf);

	clear_soft_dirty();
	show("after clear_refs", (void *)a);
	a[0] = 3;
	show("after write", (void *)a);
	return 0;
}
