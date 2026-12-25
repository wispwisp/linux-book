/* devstat.h - helpers shared by the chapter 17 examples. */
#ifndef DEVSTAT_H
#define DEVSTAT_H

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <sys/sysmacros.h>
#include <linux/fs.h>

/* The 17 counters of /sys/block/<dev>/stat (same order as /proc/diskstats). */
struct devstat {
	unsigned long long rd_ios, rd_merges, rd_sectors, rd_ticks;
	unsigned long long wr_ios, wr_merges, wr_sectors, wr_ticks;
	unsigned long long in_flight, io_ticks, time_in_queue;
	unsigned long long dc_ios, dc_merges, dc_sectors, dc_ticks;
	unsigned long long fl_ios, fl_ticks;
};

/* Read the stat file of the block device that holds file system st_dev. */
static inline int devstat_read(dev_t dev, struct devstat *s)
{
	char path[64];
	FILE *f;
	int n;

	snprintf(path, sizeof(path), "/sys/dev/block/%u:%u/stat",
		 major(dev), minor(dev));
	f = fopen(path, "r");
	if (!f)
		return -1;
	memset(s, 0, sizeof(*s));
	n = fscanf(f, "%llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu"
		   " %llu %llu %llu %llu %llu %llu",
		   &s->rd_ios, &s->rd_merges, &s->rd_sectors, &s->rd_ticks,
		   &s->wr_ios, &s->wr_merges, &s->wr_sectors, &s->wr_ticks,
		   &s->in_flight, &s->io_ticks, &s->time_in_queue,
		   &s->dc_ios, &s->dc_merges, &s->dc_sectors, &s->dc_ticks,
		   &s->fl_ios, &s->fl_ticks);
	fclose(f);
	return n >= 11 ? 0 : -1;
}

/*
 * For a regular file: the device that holds it (st_dev) and its size.
 * For a block device file (/dev/sbd0): the device itself (st_rdev) and
 * its capacity from the BLKGETSIZE64 ioctl.
 */
static inline int file_dev_size(int fd, dev_t *dev, off_t *size)
{
	struct stat st;
	unsigned long long bytes;

	if (fstat(fd, &st) < 0)
		return -1;
	if (S_ISBLK(st.st_mode)) {
		if (ioctl(fd, BLKGETSIZE64, &bytes) < 0)
			return -1;
		*dev = st.st_rdev;
		*size = (off_t)bytes;
	} else {
		*dev = st.st_dev;
		*size = st.st_size;
	}
	return 0;
}

#endif
