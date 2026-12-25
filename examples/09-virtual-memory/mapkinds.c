// The four kinds of mmap(): private/shared x anonymous/file.
// The child writes into each mapping; the parent checks what it sees
// and what ended up in the file.
// Usage: mapkinds <path to a scratch file>
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#define PAGE 4096

struct kind {
	const char *name;
	int flags;
	int file;	/* 0: anonymous, else: map this page of the file */
	char *p;
};

static void show_maps(struct kind *k, int n)
{
	char line[512], perms[8], name[256];
	unsigned long s, off;
	FILE *f = fopen("/proc/self/maps", "r");

	while (fgets(line, sizeof(line), f)) {
		name[0] = 0;
		if (sscanf(line, "%lx-%*x %7s %lx %*s %*s %255[^\n]",
			   &s, perms, &off, name) < 3)
			continue;
		for (int i = 0; i < n; i++)
			if (s == (uintptr_t)k[i].p) {
				char *base = strrchr(name, '/');
				printf("  %-13s %s off=%-5lx %s\n", k[i].name, perms,
				       off, base && base[1] ? base + 1 : name);
			}
	}
	fclose(f);
}

int main(int argc, char **argv)
{
	const char *path = argc > 1 ? argv[1] : "mapkinds.dat";
	char page[PAGE];
	int fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0644);
	struct kind k[] = {
		{ "private anon", MAP_PRIVATE | MAP_ANONYMOUS, 0, NULL },
		{ "shared anon",  MAP_SHARED | MAP_ANONYMOUS,  0, NULL },
		{ "private file", MAP_PRIVATE,                 1, NULL },
		{ "shared file",  MAP_SHARED,                  2, NULL },
	};
	int n = sizeof(k) / sizeof(k[0]);

	memset(page, 'F', PAGE);			/* file content: 'F' */
	if (fd < 0 || pwrite(fd, page, PAGE, 0) != PAGE ||
	    pwrite(fd, page, PAGE, PAGE) != PAGE) {
		perror(path);
		return 1;
	}
	for (int i = 0; i < n; i++) {
		k[i].p = mmap(NULL, PAGE, PROT_READ | PROT_WRITE, k[i].flags,
			      k[i].file ? fd : -1,
			      k[i].file ? (k[i].file - 1) * PAGE : 0);
		if (!k[i].file)
			k[i].p[0] = 'P';		/* anon content: 'P' */
	}
	show_maps(k, n);

	if (fork() == 0) {
		for (int i = 0; i < n; i++)
			k[i].p[0] = 'C';		/* the child writes 'C' */
		_exit(0);
	}
	wait(NULL);

	printf("after the child wrote 'C':\n");
	for (int i = 0; i < n; i++) {
		printf("  %-13s parent sees '%c'", k[i].name, k[i].p[0]);
		if (k[i].file && pread(fd, page, 1, (k[i].file - 1) * PAGE) == 1)
			printf(", file has '%c'", page[0]);
		printf("\n");
	}
	close(fd);
	unlink(path);
	return 0;
}
