// symloop.c: path lookup follows at most MAXSYMLINKS (40) symlinks per walk.
// Builds a chain l1 -> file, l2 -> l1, ..., and opens the ends of the chain.
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

// ANCHOR: main
int main(int argc, char **argv)
{
	const char *dir = argc > 1 ? argv[1] : "build/symloop.d";
	char name[32], target[32];
	int fd, i, n[] = { 1, 39, 40, 41 };

	mkdir(dir, 0755);
	if (chdir(dir) < 0) {
		perror(dir);
		return 1;
	}
	close(open("file", O_CREAT | O_WRONLY, 0644));
	for (i = 1; i <= 41; i++) {
		snprintf(name, sizeof(name), "l%d", i);
		if (i == 1)
			snprintf(target, sizeof(target), "file");
		else
			snprintf(target, sizeof(target), "l%d", i - 1);
		unlink(name);
		if (symlink(target, name) < 0)
			perror(name);
	}
	for (i = 0; i < 4; i++) {
		snprintf(name, sizeof(name), "l%d", n[i]);
		fd = open(name, O_RDONLY);
		printf("open(%s): %d symlinks to follow -> %s\n", name, n[i],
		       fd >= 0 ? "ok" : strerror(errno));
		if (fd >= 0)
			close(fd);
	}
	// A loop is detected the same way: by the counter, not by a graph search.
	unlink("loop-a");
	unlink("loop-b");
	if (symlink("loop-b", "loop-a") < 0 || symlink("loop-a", "loop-b") < 0)
		perror("symlink loop");
	fd = open("loop-a", O_RDONLY);
	printf("open(loop-a): loop-a -> loop-b -> loop-a ... -> %s\n",
	       fd >= 0 ? "ok" : strerror(errno));
	return 0;
}
// ANCHOR_END: main
