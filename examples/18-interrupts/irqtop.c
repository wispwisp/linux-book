// irqtop: an /proc/interrupts replacement built from /sys/kernel/irq.
//
//   irqtop            - snapshot: every IRQ with a handler, per-CPU counts
//   irqtop -d MS      - counts accumulated during MS milliseconds
//
// The total from the "intr" line of /proc/stat is printed as well: it also
// includes system vectors (local timer, IPIs, NMIs) that have no irq_desc.
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define MAX_IRQ 4096
#define MAX_CPU 256

struct irq {
	int present;
	unsigned long cnt[MAX_CPU];
	char chip[64], hwirq[16], actions[128], eff[32];
};

static struct irq a[MAX_IRQ], b[MAX_IRQ];
static int ncpu;

// Read the first line of a file into buf, strip the newline.
static int readline(const char *path, char *buf, size_t len)
{
	FILE *f = fopen(path, "r");

	buf[0] = '\0';
	if (!f)
		return -1;
	if (!fgets(buf, len, f))
		buf[0] = '\0';
	fclose(f);
	buf[strcspn(buf, "\n")] = '\0';
	return 0;
}

// ANCHOR: snapshot
static void snapshot(struct irq *t)
{
	DIR *d = opendir("/sys/kernel/irq");
	struct dirent *de;
	char path[300], buf[4096];

	if (!d) {
		perror("/sys/kernel/irq");
		exit(1);
	}
	memset(t, 0, sizeof(a));
	while ((de = readdir(d))) {
		int n = atoi(de->d_name);
		char *p, *tok;
		int cpu = 0;

		if (de->d_name[0] < '0' || de->d_name[0] > '9' || n >= MAX_IRQ)
			continue;
		struct irq *q = &t[n];

		q->present = 1;
#define ATTR(name, dst) \
	snprintf(path, sizeof(path), "/sys/kernel/irq/%d/" name, n); \
	readline(path, dst, sizeof(dst))
		ATTR("chip_name", q->chip);
		// "IR-PCI-MSIX-0000:02:00.0" -> "IR-PCI-MSIX": drop the PCI address.
		if ((p = strstr(q->chip, "-0000:")))
			*p = '\0';
		ATTR("hwirq", q->hwirq);
		ATTR("actions", q->actions);
		ATTR("per_cpu_count", buf);
		for (p = buf; (tok = strsep(&p, ",")) && cpu < MAX_CPU; cpu++)
			q->cnt[cpu] = strtoul(tok, NULL, 10);
		if (cpu > ncpu)
			ncpu = cpu;
		snprintf(path, sizeof(path), "/proc/irq/%d/effective_affinity_list", n);
		readline(path, q->eff, sizeof(q->eff));
	}
	closedir(d);
}
// ANCHOR_END: snapshot

// First number of the "intr" line in /proc/stat: all interrupts ever.
static unsigned long long stat_intr(void)
{
	FILE *f = fopen("/proc/stat", "r");
	char line[256];
	unsigned long long v = 0;

	while (f && fgets(line, sizeof(line), f))
		if (sscanf(line, "intr %llu", &v) == 1)
			break;
	if (f)
		fclose(f);
	return v;
}

int main(int argc, char **argv)
{
	long ms = 0;
	unsigned long long t0, t1, devsum = 0;

	if (argc == 3 && strcmp(argv[1], "-d") == 0)
		ms = atol(argv[2]);

	t0 = stat_intr();
	snapshot(a);
	if (ms) {
		struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L };

		nanosleep(&ts, NULL);
		snapshot(b);
	}
	t1 = stat_intr();

	printf("%4s", "IRQ");
	for (int c = 0; c < ncpu; c++)
		printf(" %6s%-3d", "CPU", c);
	printf(" %-11s %5s %-3s %s\n", "chip", "hwirq", "eff", "actions");

	for (int n = 0; n < MAX_IRQ; n++) {
		struct irq *q = ms ? &b[n] : &a[n];
		unsigned long sum = 0, v[MAX_CPU];

		if (!q->present || !q->actions[0])
			continue;
		for (int c = 0; c < ncpu; c++) {
			v[c] = ms ? b[n].cnt[c] - a[n].cnt[c] : a[n].cnt[c];
			sum += v[c];
		}
		devsum += sum;
		if (ms && sum == 0)
			continue;
		printf("%4d", n);
		for (int c = 0; c < ncpu; c++)
			printf(" %9lu", v[c]);
		printf(" %-11.11s %5s %-3s %s\n", q->chip, q->hwirq, q->eff, q->actions);
	}
	if (ms) {
		printf("all interrupts (/proc/stat intr): %llu in %ld ms\n", t1 - t0, ms);
		printf("device IRQs above:               %llu\n", devsum);
		printf("system vectors (timer, IPI, NMI): %llu\n", t1 - t0 - devsum);
	}
	return 0;
}
