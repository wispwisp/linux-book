/*
 * blkwhere.c - find the block device that holds a file and print what the
 * block layer knows about it: partition offset, queue limits, scheduler,
 * hardware queues and the CPUs mapped to each of them.
 *
 * usage: blkwhere PATH   (a file, or a block device file like /dev/sda)
 */
#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

static char *readstr(const char *dir, const char *name, char *buf, size_t len)
{
	char path[PATH_MAX];
	FILE *f;

	snprintf(path, sizeof(path), "%s/%s", dir, name);
	f = fopen(path, "r");
	if (!f || !fgets(buf, len, f)) {
		if (f)
			fclose(f);
		snprintf(buf, len, "-");
		return buf;
	}
	fclose(f);
	buf[strcspn(buf, "\n")] = 0;
	return buf;
}

int main(int argc, char **argv)
{
	static const char *qattr[] = {
		"scheduler", "nr_requests", "max_sectors_kb", "max_hw_sectors_kb",
		"max_segments", "logical_block_size", "physical_block_size",
		"rotational", "read_ahead_kb", "write_cache", "nomerges", NULL
	};
	char link[64], dev[PATH_MAX], disk[PATH_MAX], q[PATH_MAX + 16];
	char buf[256], buf2[256];
	struct stat st;
	struct dirent *de;
	DIR *d;
	int i, nr = 0;

	if (argc != 2) {
		fprintf(stderr, "usage: %s PATH\n", argv[0]);
		return 2;
	}
	// ANCHOR: find
	if (stat(argv[1], &st) < 0) {
		perror(argv[1]);
		return 1;
	}
	/* For /dev/sda itself look at the device it names, not at /dev. */
	if (S_ISBLK(st.st_mode))
		st.st_dev = st.st_rdev;
	snprintf(link, sizeof(link), "/sys/dev/block/%u:%u",
		 major(st.st_dev), minor(st.st_dev));
	if (!realpath(link, dev)) {
		fprintf(stderr, "%u:%u is not a block device (st_dev of a"
			" non-disk file system?)\n", major(st.st_dev), minor(st.st_dev));
		return 1;
	}
	snprintf(disk, sizeof(disk), "%s", dev);
	/* A partition has a "partition" attribute; its parent is the disk. */
	if (strcmp(readstr(dev, "partition", buf, sizeof(buf)), "-") != 0) {
		*strrchr(disk, '/') = 0;
		printf("%s: device %u:%u = partition %s of %s\n", argv[1],
		       major(st.st_dev), minor(st.st_dev), strrchr(dev, '/') + 1,
		       strrchr(disk, '/') + 1);
		printf("  starts at sector %s, %s sectors long\n",
		       readstr(dev, "start", buf, sizeof(buf)),
		       readstr(dev, "size", buf2, sizeof(buf2)));
	} else {
		printf("%s: device %u:%u = whole disk %s\n", argv[1],
		       major(st.st_dev), minor(st.st_dev), strrchr(disk, '/') + 1);
	}
	// ANCHOR_END: find

	snprintf(q, sizeof(q), "%s/queue", disk);
	printf("queue limits and settings (%s/queue):\n", strrchr(disk, '/') + 1);
	for (i = 0; qattr[i]; i++)
		printf("  %-20s %s\n", qattr[i], readstr(q, qattr[i], buf, sizeof(buf)));

	snprintf(q, sizeof(q), "%s/mq", disk);
	d = opendir(q);
	if (!d) {
		printf("no mq/ directory: bio-based driver without blk-mq\n");
		return 0;
	}
	while ((de = readdir(d)) != NULL)
		if (de->d_name[0] != '.')
			nr++;
	closedir(d);
	printf("hardware queues: %d\n", nr);
	for (i = 0; i < nr; i++) {
		char hq[PATH_MAX + 32];

		snprintf(hq, sizeof(hq), "%s/%d", q, i);
		printf("  hctx %-2d cpus %-12s tags %s\n", i,
		       readstr(hq, "cpu_list", buf, sizeof(buf)),
		       readstr(hq, "nr_tags", buf2, sizeof(buf2)));
	}
	return 0;
}
