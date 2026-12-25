/*
 * Show how the kernel sees the scheduling parameters of a task:
 * policy, nice, prio (as in /proc/<pid>/stat), weight and slice.
 * Then change them step by step with sched_setattr(2).
 */
#include "sched_util.h"
#include <errno.h>

static const char *policy_name(unsigned int p)
{
	switch (p) {
	case SCHED_OTHER:    return "SCHED_OTHER";
	case SCHED_FIFO:     return "SCHED_FIFO";
	case SCHED_RR:       return "SCHED_RR";
	case SCHED_BATCH:    return "SCHED_BATCH";
	case SCHED_IDLE:     return "SCHED_IDLE";
	case SCHED_DEADLINE: return "SCHED_DEADLINE";
	default:             return "?";
	}
}

/* Fields 18 (priority) and 19 (nice) of /proc/self/stat. */
static void stat_prio(int *prio, int *nice)
{
	char buf[1024], *p;
	FILE *f = fopen("/proc/self/stat", "r");

	if (!f || !fgets(buf, sizeof(buf), f))
		die("/proc/self/stat");
	fclose(f);
	p = strrchr(buf, ')') + 2;	/* field 3, the state */
	for (int field = 3; field < 18; field++)
		p = strchr(p, ' ') + 1;
	sscanf(p, "%d %d", prio, nice);
}

/* se.load.weight from /proc/self/sched (scaled by 1024 on 64-bit). */
static long long sched_weight(void)
{
	char line[256];
	long long w = -1;
	FILE *f = fopen("/proc/self/sched", "r");

	if (!f)
		return -1;
	while (fgets(line, sizeof(line), f))
		if (!strncmp(line, "se.load.weight", 14))
			w = atoll(strchr(line, ':') + 1);
	fclose(f);
	return w;
}

static void show(const char *what)
{
	struct sched_attr a = { 0 };
	int prio, nice;

	if (sched_getattr(0, &a, sizeof(a), 0))
		die("sched_getattr");
	stat_prio(&prio, &nice);
	printf("%-22s %-12s nice=%3d stat.prio=%3d weight=%-5lld slice=%llu ns\n",
	       what, policy_name(a.sched_policy), a.sched_nice, prio,
	       sched_weight() / 1024, (unsigned long long)a.sched_runtime);
}

// ANCHOR: set
static void set(const char *what, unsigned int policy, int nice,
		unsigned int rtprio, unsigned long long runtime)
{
	struct sched_attr a = {
		.size = sizeof(a),
		.sched_policy = policy,
		.sched_nice = nice,
		.sched_priority = rtprio,
		.sched_runtime = runtime,
	};

	if (sched_setattr(0, &a, 0)) {
		printf("%-22s sched_setattr: %s\n", what, strerror(errno));
		return;
	}
	show(what);
}

int main(void)
{
	show("initial");
	set("nice 5", SCHED_OTHER, 5, 0, 0);
	set("nice 5, slice 10 ms", SCHED_OTHER, 5, 0, 10000000);
	set("nice 0 (raise back)", SCHED_OTHER, 0, 0, 0);
	set("SCHED_BATCH", SCHED_BATCH, 5, 0, 0);
	set("SCHED_IDLE", SCHED_IDLE, 5, 0, 0);
	set("back to SCHED_OTHER", SCHED_OTHER, 5, 0, 0);
	set("SCHED_FIFO 10", SCHED_FIFO, 0, 10, 0);
	return 0;
}
// ANCHOR_END: set
