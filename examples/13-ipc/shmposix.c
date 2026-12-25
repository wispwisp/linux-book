/* shmposix: POSIX shared memory between a parent and a child.
 * shm_open() creates a file in /dev/shm (tmpfs); both processes map it
 * with MAP_SHARED and see the same physical pages.
 */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static void show_mapping(const char *who, const void *addr)
{
	char line[512], want[32];
	FILE *f = fopen("/proc/self/maps", "r");

	snprintf(want, sizeof(want), "%lx-", (unsigned long)addr);
	while (f && fgets(line, sizeof(line), f))
		if (strncmp(line, want, strlen(want)) == 0) {
			/* squeeze the column padding to keep the line short */
			char out[512], *o = out;
			for (char *c = line; *c; c++)
				if (!(*c == ' ' && c[1] == ' '))
					*o++ = *c;
			*o = '\0';
			printf("%-6s maps: %s", who, out);
		}
	if (f)
		fclose(f);
}

int main(void)
{
	char name[64];
	snprintf(name, sizeof(name), "/ipc-demo-%d", getpid());

	// ANCHOR: create
	int fd = shm_open(name, O_RDWR | O_CREAT | O_EXCL, 0600);
	if (fd < 0 || ftruncate(fd, 4096) < 0) {
		perror("shm_open");
		return 1;
	}
	char *p = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	if (p == MAP_FAILED) {
		perror("mmap");
		return 1;
	}
	// ANCHOR_END: create
	struct stat st;
	char path[80];
	snprintf(path, sizeof(path), "/dev/shm%s", name);
	if (stat(path, &st) == 0)
		printf("file   %s size=%lld inode=%lu\n", path, (long long)st.st_size,
		       (unsigned long)st.st_ino);
	show_mapping("parent", p);

	pid_t pid = fork();
	if (pid == 0) {
		/* The child writes through its own copy of the mapping. */
		snprintf(p, 4096, "written by child %d", getpid());
		_exit(0);
	}
	waitpid(pid, NULL, 0);
	printf("parent reads: \"%s\"\n", p);

	shm_unlink(name);	/* the name goes away; the mapping stays valid */
	printf("after shm_unlink: %s\n", access(path, F_OK) == 0 ? "still there" : "gone");
	printf("parent reads again: \"%s\"\n", p);
	show_mapping("parent", p);
	return 0;
}
