/*
 * slabgrow: make the kernel allocate many small objects and watch the
 * slab counters in /proc/meminfo.  Every stat() of a missing file name
 * leaves a negative dentry in the dentry cache (a slab cache).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static long meminfo(const char *key)
{
	char line[256];
	long kb = -1;
	size_t n = strlen(key);
	FILE *f = fopen("/proc/meminfo", "r");

	while (f && fgets(line, sizeof(line), f))
		if (!strncmp(line, key, n) && line[n] == ':') {
			kb = atol(line + n + 1);
			break;
		}
	if (f)
		fclose(f);
	return kb;
}

int main(int argc, char **argv)
{
	long count = argc > 1 ? atol(argv[1]) : 200000;
	const char *dir = argc > 2 ? argv[2] : "/tmp";
	char name[64];
	struct stat st;
	long s0 = meminfo("Slab"), r0 = meminfo("SReclaimable");
	long u0 = meminfo("SUnreclaim");

	// ANCHOR: loop
	for (long i = 0; i < count; i++) {
		snprintf(name, sizeof(name), "%s/no-such-file-%d-%ld", dir,
			 (int)getpid(), i);
		stat(name, &st);	/* fails with ENOENT, dentry stays cached */
	}
	// ANCHOR_END: loop

	long s1 = meminfo("Slab"), r1 = meminfo("SReclaimable");
	long u1 = meminfo("SUnreclaim");

	printf("%ld failed stat() calls\n", count);
	printf("Slab          %8ld kB -> %8ld kB  (%+ld kB)\n", s0, s1, s1 - s0);
	printf("SReclaimable  %8ld kB -> %8ld kB  (%+ld kB)\n", r0, r1, r1 - r0);
	printf("SUnreclaim    %8ld kB -> %8ld kB  (%+ld kB)\n", u0, u1, u1 - u0);
	printf("per object    %ld bytes\n", (r1 - r0) * 1024 / count);
	return 0;
}
