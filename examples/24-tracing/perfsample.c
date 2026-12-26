/*
 * perfsample.c - a tiny "perf record" + "perf report": sample the
 * instruction pointer of our own process through perf_event_open(2) and
 * read the samples from the mmap'ed ring buffer.
 *
 * Two functions do the same kind of work; hot() does three times more of
 * it, so about 3/4 of the samples should land in hot().
 *
 * Exit code 77 means "perf_event_open is not permitted here".
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <linux/perf_event.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

#define DATA_PAGES 64		/* must be a power of two */

volatile double sink;

/* Inlined, so the loop really lives inside hot() and cold(). */
static inline __attribute__((always_inline)) void spin(long n)
{
	double x = 1.0;

	for (long i = 0; i < n; i++)
		x = x * 1.0000001 + 1e-9;
	sink = x;
}

__attribute__((noinline)) void hot(void)  { spin(300000000); }
__attribute__((noinline)) void cold(void) { spin(100000000); }

// ANCHOR: record
/* A PERF_RECORD_SAMPLE with sample_type = IP | TID. */
struct sample {
	struct perf_event_header header;
	uint64_t ip;
	uint32_t pid, tid;
};
// ANCHOR_END: record

struct bucket { const char *name; long count; };

static void account(struct bucket *b, int *nb, uint64_t ip)
{
	Dl_info di;
	const char *name = "[unknown]";

	if (dladdr((void *)ip, &di) && di.dli_sname)
		name = di.dli_sname;
	for (int i = 0; i < *nb; i++)
		if (strcmp(b[i].name, name) == 0) {
			b[i].count++;
			return;
		}
	if (*nb < 32)
		b[(*nb)++] = (struct bucket){ name, 1 };
}

static int by_count(const void *x, const void *y)
{
	return ((const struct bucket *)y)->count - ((const struct bucket *)x)->count;
}

int main(void)
{
	struct perf_event_attr attr;
	long pg = sysconf(_SC_PAGESIZE);
	struct bucket b[32];
	int nb = 0, fd;
	long total = 0, lost = 0;

// ANCHOR: attr
	memset(&attr, 0, sizeof(attr));
	attr.size = sizeof(attr);
	attr.type = PERF_TYPE_HARDWARE;
	attr.config = PERF_COUNT_HW_CPU_CYCLES;
	attr.freq = 1;
	attr.sample_freq = 1000;	/* about 1000 samples per second */
	attr.sample_type = PERF_SAMPLE_IP | PERF_SAMPLE_TID;
	attr.disabled = 1;
	attr.exclude_kernel = 1;
	attr.exclude_hv = 1;
	fd = syscall(SYS_perf_event_open, &attr, 0, -1, -1, 0);
	if (fd < 0 && (errno == ENOENT || errno == EOPNOTSUPP)) {
		/* No hardware PMU (e.g. a VM): fall back to an hrtimer. */
		attr.type = PERF_TYPE_SOFTWARE;
		attr.config = PERF_COUNT_SW_CPU_CLOCK;
		fd = syscall(SYS_perf_event_open, &attr, 0, -1, -1, 0);
	}
// ANCHOR_END: attr
	if (fd < 0) {
		int e = errno;

		fprintf(stderr, "perf_event_open: %s\n", strerror(e));
		return (e == EACCES || e == EPERM) ? 77 : 1;
	}

// ANCHOR: mmap
	/* One control page plus 2^n data pages. */
	size_t len = (1 + DATA_PAGES) * pg;
	struct perf_event_mmap_page *meta =
		mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	if (meta == MAP_FAILED) {
		perror("mmap");
		return 1;
	}
	char *data = (char *)meta + meta->data_offset;
	uint64_t size = meta->data_size;

	ioctl(fd, PERF_EVENT_IOC_ENABLE, 0);
	hot();
	cold();
	ioctl(fd, PERF_EVENT_IOC_DISABLE, 0);

	/* The kernel advances data_head; we consume up to it. */
	uint64_t head = __atomic_load_n(&meta->data_head, __ATOMIC_ACQUIRE);
	uint64_t tail = meta->data_tail;

	while (tail < head) {
		struct sample s;
		size_t off = tail % size, first = size - off;

		/* A record may wrap around the end of the buffer. */
		if (first >= sizeof(s)) {
			memcpy(&s, data + off, sizeof(s));
		} else {
			memcpy(&s, data + off, first);
			memcpy((char *)&s + first, data, sizeof(s) - first);
		}
		if (s.header.type == PERF_RECORD_SAMPLE) {
			account(b, &nb, s.ip);
			total++;
		} else if (s.header.type == PERF_RECORD_LOST) {
			lost++;
		}
		tail += s.header.size;
	}
	__atomic_store_n(&meta->data_tail, tail, __ATOMIC_RELEASE);
// ANCHOR_END: mmap

	printf("event: %s, %ld samples, %ld lost records, %llu bytes in buffer\n",
	       attr.type == PERF_TYPE_HARDWARE ? "cycles" : "cpu-clock",
	       total, lost, (unsigned long long)head);
	if (total == 0)
		return 1;
	qsort(b, nb, sizeof(b[0]), by_count);
	for (int i = 0; i < nb; i++)
		printf("  %6.2f%%  %s\n", 100.0 * b[i].count / total, b[i].name);
	return 0;
}
