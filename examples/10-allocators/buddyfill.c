/*
 * buddyfill: watch the buddy allocator free lists of one zone while this
 * process faults in a large anonymous buffer and then unmaps it.
 *
 *   buddyfill [MiB] [zone]      defaults: 1024 Normal
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#define NR_ORDERS 11

static int read_zone(const char *zone, long cnt[NR_ORDERS])
{
	char line[512], name[32];
	FILE *f = fopen("/proc/buddyinfo", "r");
	int found = 0;

	while (f && fgets(line, sizeof(line), f)) {
		int off;

		/* "Node 0, zone   Normal  65186  30690 ..." */
		if (sscanf(line, "Node %*d, zone %31s%n", name, &off) != 1 ||
		    strcmp(name, zone))
			continue;
		char *p = line + off;
		for (int o = 0; o < NR_ORDERS; o++)
			cnt[o] = strtol(p, &p, 10);
		found = 1;
		break;
	}
	if (f)
		fclose(f);
	return found;
}

static void show(const char *what, const long *a, const long *b)
{
	long pages = 0;

	printf("%-12s", what);
	for (int o = 0; o < NR_ORDERS; o++) {
		printf(" %+6ld", b[o] - a[o]);
		pages += (b[o] - a[o]) << o;
	}
	printf("  %+ld MiB\n", pages / 256);
}

int main(int argc, char **argv)
{
	size_t mib = argc > 1 ? strtoul(argv[1], NULL, 0) : 1024;
	const char *zone = argc > 2 ? argv[2] : "Normal";
	size_t len = mib << 20;
	long before[NR_ORDERS], filled[NR_ORDERS], after[NR_ORDERS];

	if (!read_zone(zone, before)) {
		fprintf(stderr, "zone %s not found\n", zone);
		return 1;
	}
	char *buf = mmap(NULL, len, PROT_READ | PROT_WRITE,
			 MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (buf == MAP_FAILED) {
		perror("mmap");
		return 1;
	}
	madvise(buf, len, MADV_NOHUGEPAGE);	/* order-0 faults only */
	for (size_t off = 0; off < len; off += 4096)
		buf[off] = 1;
	read_zone(zone, filled);
	munmap(buf, len);
	read_zone(zone, after);

	printf("zone %s, %zu MiB touched; change in free blocks per order\n",
	       zone, mib);
	printf("%-12s", "order");
	for (int o = 0; o < NR_ORDERS; o++)
		printf(" %6d", o);
	printf("  free\n");
	show("after touch", before, filled);
	show("after munmap", filled, after);
	return 0;
}
