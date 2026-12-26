/*
 * minift.c - a user-space model of dynamic ftrace.
 *
 * The program is compiled with -pg -mfentry -mrecord-mcount, so every
 * function starts with "call __fentry__" and the address of each such call
 * is recorded in the __mcount_loc section. Like the kernel at boot, we turn
 * all call sites into 5-byte NOPs, then patch selected ones into
 * "call ft_caller" (function tracer) and, in graph mode, hook the return
 * address (function_graph tracer). Events go to a buffer and are printed
 * after tracing is disabled.
 *
 * Usage: minift [-g] [pattern...]   (default pattern: "*")
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <fnmatch.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#define notrace __attribute__((no_instrument_function))
#define MCOUNT_INSN_SIZE 5

/* Linker-provided bounds of the __mcount_loc section. */
extern unsigned long __start___mcount_loc[], __stop___mcount_loc[];
extern void __fentry__(void), ft_caller(void), ft_return(void);

// ANCHOR: nop
/* The same 5-byte NOP that x86 uses (x86_nops[5]). */
static const unsigned char nop5[MCOUNT_INSN_SIZE] = { 0x0f, 0x1f, 0x44, 0x00, 0x00 };

static notrace void make_call(unsigned char *insn, unsigned long ip, void *target)
{
	int32_t rel = (int32_t)((unsigned long)target - (ip + MCOUNT_INSN_SIZE));

	insn[0] = 0xe8;				/* call rel32 */
	memcpy(insn + 1, &rel, sizeof(rel));
}

/* Replace 5 bytes at ip, but only if they hold what we expect. */
static notrace int patch(unsigned long ip, const unsigned char *old,
			 const unsigned char *new)
{
	long pg = sysconf(_SC_PAGESIZE);
	void *page = (void *)(ip & ~(pg - 1));

	if (memcmp((void *)ip, old, MCOUNT_INSN_SIZE) != 0)
		return -1;			/* like ftrace_verify_code() */
	if (mprotect(page, 2 * pg, PROT_READ | PROT_WRITE | PROT_EXEC))
		return -1;
	memcpy((void *)ip, new, MCOUNT_INSN_SIZE);
	mprotect(page, 2 * pg, PROT_READ | PROT_EXEC);
	return 0;
}
// ANCHOR_END: nop

/* ---- the "ring buffer": a fixed array of events ---- */
enum { EV_FUNC, EV_ENTRY, EV_EXIT };
struct event {
	int type, depth;
	unsigned long ip, parent;
	long long ns;
	long retval;
};
#define MAX_EVENTS 256
static struct event events[MAX_EVENTS];
static int nr_events, lost_events;

/* ---- the shadow return stack of the graph tracer (ret_stack) ---- */
struct ret_entry { unsigned long ret, func; long long start; };
static struct ret_entry ret_stack[64];
static int depth;
static int graph_mode;

static notrace long long now_ns(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

static notrace struct event *reserve(void)
{
	if (nr_events == MAX_EVENTS) {
		lost_events++;
		return NULL;
	}
	return &events[nr_events++];
}

// ANCHOR: handler
/* Called from ft_caller at the entry of every enabled function. */
notrace void ft_handler(unsigned long ip, unsigned long parent_ip,
			unsigned long *parent_slot)
{
	struct event *e = reserve();

	if (!graph_mode) {
		if (e)
			*e = (struct event){ .type = EV_FUNC, .ip = ip, .parent = parent_ip };
		return;
	}
	if (e)
		*e = (struct event){ .type = EV_ENTRY, .ip = ip, .depth = depth };
	/* Remember the real return address and divert the return to us. */
	ret_stack[depth] = (struct ret_entry){ *parent_slot, ip, now_ns() };
	depth++;
	*parent_slot = (unsigned long)ft_return;
}

/* Called from ft_return when a hooked function returns. */
notrace unsigned long ft_graph_return(long retval)
{
	struct ret_entry *r = &ret_stack[--depth];
	struct event *e = reserve();

	if (e)
		*e = (struct event){ .type = EV_EXIT, .ip = r->func, .depth = depth,
				     .ns = now_ns() - r->start, .retval = retval };
	return r->ret;
}
// ANCHOR_END: handler

/* ---- the traced workload ---- */
__attribute__((noinline)) int leaf(int x)
{
	return x * 3 + 1;
}

__attribute__((noinline)) int middle(int x)
{
	return leaf(x) + leaf(x + 1);
}

__attribute__((noinline)) int work(int n)
{
	int s = 0;

	for (int i = 0; i < n; i++)
		s += middle(i);
	return s;
}

/* ---- control: init, enable, disable, print ---- */
static notrace const char *name_of(unsigned long ip, char *buf, size_t len)
{
	Dl_info di;

	if (dladdr((void *)ip, &di) && di.dli_sname)
		snprintf(buf, len, "%s", di.dli_sname);
	else
		snprintf(buf, len, "%#lx", ip);
	return buf;
}

static notrace int matches(unsigned long ip, int argc, char **argv)
{
	char name[64];

	name_of(ip, name, sizeof(name));
	if (argc == 0)
		return 1;
	for (int i = 0; i < argc; i++)
		if (fnmatch(argv[i], name, 0) == 0)
			return 1;
	return 0;
}

// ANCHOR: update
/* Like ftrace_update_code(): every recorded call becomes a NOP. */
static notrace int ft_init(void)
{
	unsigned char call[MCOUNT_INSN_SIZE];
	int n = 0;

	for (unsigned long *p = __start___mcount_loc; p < __stop___mcount_loc; p++) {
		make_call(call, *p, __fentry__);
		if (patch(*p, call, nop5) == 0)
			n++;
	}
	return n;
}

/* Like ftrace_replace_code(): NOP <-> call ft_caller for chosen sites. */
static notrace int ft_set(int enable, int argc, char **argv)
{
	unsigned char call[MCOUNT_INSN_SIZE];
	int n = 0;

	for (unsigned long *p = __start___mcount_loc; p < __stop___mcount_loc; p++) {
		if (!matches(*p, argc, argv))
			continue;
		make_call(call, *p, ft_caller);
		if (patch(*p, enable ? nop5 : call, enable ? call : nop5) == 0)
			n++;
	}
	return n;
}
// ANCHOR_END: update

/* Show the 5 bytes at a call site and what they mean. */
static notrace void show_site(const char *when, unsigned long ip)
{
	const unsigned char *b = (const unsigned char *)ip;
	char name[64], target[64];
	Dl_info di;
	int32_t rel;

	dladdr((void *)ip, &di);
	snprintf(name, sizeof(name), "%s+%#lx", di.dli_sname,
		 ip - (unsigned long)di.dli_saddr);
	if (b[0] == 0xe8) {
		memcpy(&rel, b + 1, sizeof(rel));
		snprintf(target, sizeof(target), "call %s",
			 name_of(ip + MCOUNT_INSN_SIZE + rel, name + 32, 32));
	} else {
		snprintf(target, sizeof(target), "nop");
	}
	printf("%-9s %s: %02x %02x %02x %02x %02x  (%s)\n", when, name,
	       b[0], b[1], b[2], b[3], b[4], target);
}

static notrace void print_trace(void)
{
	char a[64], b[64];

	for (int i = 0; i < nr_events; i++) {
		struct event *e = &events[i];

		switch (e->type) {
		case EV_FUNC:
			printf("  %s <-%s\n", name_of(e->ip, a, sizeof(a)),
			       name_of(e->parent, b, sizeof(b)));
			break;
		case EV_ENTRY:
			if (i + 1 < nr_events && e[1].type == EV_EXIT) {
				/* A leaf: entry and exit fit on one line. */
				printf("  %7.3f us  | %*s%s(); /* = %ld */\n", e[1].ns / 1000.0,
				       2 * e->depth, "", name_of(e->ip, a, sizeof(a)),
				       e[1].retval);
				i++;
				break;
			}
			printf("  %10s  | %*s%s() {\n", "", 2 * e->depth, "",
			       name_of(e->ip, a, sizeof(a)));
			break;
		case EV_EXIT:
			printf("  %7.3f us  | %*s} /* %s = %ld */\n", e->ns / 1000.0,
			       2 * e->depth, "", name_of(e->ip, a, sizeof(a)), e->retval);
			break;
		}
	}
	if (lost_events)
		printf("  ... %d events lost (buffer full)\n", lost_events);
}

notrace int main(int argc, char **argv)
{
	int opt = 1;

	if (argc > 1 && strcmp(argv[1], "-g") == 0) {
		graph_mode = 1;
		opt = 2;
	}
	unsigned long site = 0;

	for (unsigned long *p = __start___mcount_loc; p < __stop___mcount_loc; p++)
		if (matches(*p, argc - opt, argv + opt))
			site = *p;	/* the last enabled site, to show its bytes */
	if (site)
		show_site("compiled", site);
	printf("mcount records: %ld, converted to NOP: %d\n",
	       (long)(__stop___mcount_loc - __start___mcount_loc), ft_init());
	if (site)
		show_site("boot", site);
	printf("enabled: %d\n", ft_set(1, argc - opt, argv + opt));
	if (site)
		show_site("enabled", site);
	int r = work(2);
	printf("disabled: %d\n", ft_set(0, argc - opt, argv + opt));
	printf("work(2) = %d, %d events:\n", r, nr_events);
	print_trace();
	return 0;
}
