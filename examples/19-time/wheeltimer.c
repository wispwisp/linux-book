// SPDX-License-Identifier: GPL-2.0
// wheeltimer: arm several timer_list timers with different timeouts and
// report, for each one, how late it really fired. The lateness comes from
// the granularity of the timer wheel level the timer landed in.
#include <linux/jiffies.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/timekeeping.h>
#include <linux/timer.h>

// Timeouts in milliseconds; with HZ=1000 one jiffy is one millisecond.
static const unsigned int timeouts_ms[] = { 1, 10, 100, 1000, 5000 };
#define NTIMERS ARRAY_SIZE(timeouts_ms)

// ANCHOR: struct
struct probe {
	struct timer_list timer;
	unsigned long armed_jiffies;
	u64 armed_ns;
	unsigned int timeout_ms;
};
// ANCHOR_END: struct

static struct probe probes[NTIMERS];

// ANCHOR: callback
// Runs in TIMER_SOFTIRQ on the CPU whose wheel held the timer.
static void probe_fn(struct timer_list *t)
{
	struct probe *p = timer_container_of(p, t, timer);
	u64 waited_us = (ktime_get_ns() - p->armed_ns) / NSEC_PER_USEC;

	pr_info("wheeltimer: %4u ms timer: waited %llu us, %lu jiffies, cpu %d, in_softirq %d\n",
		p->timeout_ms, waited_us, jiffies - p->armed_jiffies,
		smp_processor_id(), in_serving_softirq() ? 1 : 0);
}
// ANCHOR_END: callback

// ANCHOR: init
static int __init wheeltimer_init(void)
{
	pr_info("wheeltimer: HZ=%d jiffies=%lu\n", HZ, jiffies);
	for (int i = 0; i < NTIMERS; i++) {
		struct probe *p = &probes[i];

		p->timeout_ms = timeouts_ms[i];
		timer_setup(&p->timer, probe_fn, 0);
		p->armed_jiffies = jiffies;
		p->armed_ns = ktime_get_ns();
		mod_timer(&p->timer, p->armed_jiffies + msecs_to_jiffies(p->timeout_ms));
	}
	return 0;
}

static void __exit wheeltimer_exit(void)
{
	// Wait for a running callback and make sure the timer is gone.
	for (int i = 0; i < NTIMERS; i++)
		timer_delete_sync(&probes[i].timer);
}
// ANCHOR_END: init

module_init(wheeltimer_init);
module_exit(wheeltimer_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Measure how late timer_list timers fire");
