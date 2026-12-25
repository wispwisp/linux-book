/*
 * diskstat.c - a tiny iostat -x: sample /proc/diskstats twice and derive
 * rates, average request size, latency, queue size and utilization.
 *
 * usage: diskstat DEV [INTERVAL_MS] [COUNT]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "devstat.h"

static int sample(const char *dev, struct devstat *s, double *t_ms)
{
	char line[512], name[64];
	unsigned maj, min;
	struct timespec ts;
	FILE *f = fopen("/proc/diskstats", "r");
	int found = 0;

	if (!f)
		return -1;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	*t_ms = ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
	while (fgets(line, sizeof(line), f)) {
		memset(s, 0, sizeof(*s));
		if (sscanf(line, "%u %u %63s %llu %llu %llu %llu %llu %llu %llu %llu"
			   " %llu %llu %llu %llu %llu %llu %llu %llu %llu",
			   &maj, &min, name,
			   &s->rd_ios, &s->rd_merges, &s->rd_sectors, &s->rd_ticks,
			   &s->wr_ios, &s->wr_merges, &s->wr_sectors, &s->wr_ticks,
			   &s->in_flight, &s->io_ticks, &s->time_in_queue,
			   &s->dc_ios, &s->dc_merges, &s->dc_sectors, &s->dc_ticks,
			   &s->fl_ios, &s->fl_ticks) >= 14 && strcmp(name, dev) == 0) {
			found = 1;
			break;
		}
	}
	fclose(f);
	return found ? 0 : -1;
}

static double ratio(double a, double b)
{
	return b > 0 ? a / b : 0.0;
}

int main(int argc, char **argv)
{
	struct devstat p, c;
	double tp, tc;
	int interval = argc > 2 ? atoi(argv[2]) : 1000;
	int count = argc > 3 ? atoi(argv[3]) : 1;

	if (argc < 2) {
		fprintf(stderr, "usage: %s DEV [INTERVAL_MS] [COUNT]\n", argv[0]);
		return 2;
	}
	if (sample(argv[1], &p, &tp) < 0) {
		fprintf(stderr, "%s: not found in /proc/diskstats\n", argv[1]);
		return 1;
	}
	printf("%-8s %8s %8s %8s %8s %8s %8s %8s %8s %6s %6s\n", "Device",
	       "r/s", "rkB/s", "rrqm/s", "r_await", "w/s", "wkB/s",
	       "w_await", "areq-sz", "aqu-sz", "%util");
	while (count-- > 0) {
		usleep(interval * 1000);
		sample(argv[1], &c, &tc);
		// ANCHOR: compute
		double dt = tc - tp;			/* milliseconds */
		double rd = c.rd_ios - p.rd_ios, wr = c.wr_ios - p.wr_ios;
		double rs = c.rd_sectors - p.rd_sectors;
		double ws = c.wr_sectors - p.wr_sectors;

		printf("%-8s %8.1f %8.1f %8.1f %8.2f %8.1f %8.1f %8.2f %8.1f %6.2f %6.1f\n",
		       argv[1],
		       rd * 1000 / dt, rs / 2 * 1000 / dt,
		       (c.rd_merges - p.rd_merges) * 1000.0 / dt,
		       ratio(c.rd_ticks - p.rd_ticks, rd),
		       wr * 1000 / dt, ws / 2 * 1000 / dt,
		       ratio(c.wr_ticks - p.wr_ticks, wr),
		       ratio((rs + ws) / 2, rd + wr),
		       (c.time_in_queue - p.time_in_queue) / dt,
		       (c.io_ticks - p.io_ticks) * 100.0 / dt);
		// ANCHOR_END: compute
		p = c;
		tp = tc;
	}
	return 0;
}
