// walkcost.c: the cost of path lookup grows with the number of components.
// Creates d/d/d/... and times access(F_OK) on paths of different depth.
// access() with F_OK does the lookup and nothing else; all names are in dcache.
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define LOOPS 200000

static double now(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

// Average time of faccessat(dfd, path, F_OK) in nanoseconds.
static double cost(int dfd, const char *path)
{
	double start = now();

	for (int i = 0; i < LOOPS; i++)
		if (faccessat(dfd, path, F_OK, 0) < 0) {
			perror(path);
			exit(1);
		}
	return (now() - start) / LOOPS * 1e9;
}

// ANCHOR: main
int main(int argc, char **argv)
{
	const char *dir = argc > 1 ? argv[1] : "build/walk.d";
	int depths[] = { 1, 2, 4, 8, 16, 32, 64 };
	char path[1024] = "", *p;
	int dfd;

	mkdir(dir, 0755);
	if (chdir(dir) < 0) {
		perror(dir);
		return 1;
	}
	// Build d/d/.../d 64 levels deep.
	for (int i = 0; i < 64; i++) {
		strcat(path, i ? "/d" : "d");
		mkdir(path, 0755);
	}
	printf("%-8s %s\n", "depth", "ns per access()");
	for (unsigned i = 0; i < sizeof(depths) / sizeof(depths[0]); i++) {
		path[2 * depths[i] - 1] = '\0';
		printf("%-8d %.0f\n", depths[i], cost(AT_FDCWD, path));
		path[2 * depths[i] - 1] = '/';
	}
	// The same deepest file, but relative to an open directory near it.
	path[2 * 64 - 1] = '\0';
	path[2 * 63 - 1] = '\0';
	dfd = open(path, O_DIRECTORY | O_RDONLY);
	printf("faccessat(fd of depth 63, \"d\"): %.0f\n", cost(dfd, "d"));
	// Dots are components too.
	p = path;
	strcpy(p, "d/./d/../d/./d/../d");
	printf("\"%s\": %.0f\n", p, cost(AT_FDCWD, p));
	return 0;
}
// ANCHOR_END: main
