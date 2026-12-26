// SPDX-License-Identifier: GPL-2.0
// hrprobe: run a periodic hrtimer and measure how late each expiry is
// relative to its programmed expiry time. Reports at unload.
#include <linux/hrtimer.h>
#include <linux/ktime.h>
#include <linux/module.h>

static unsigned int period_us = 100;
module_param(period_us, uint, 0444);
MODULE_PARM_DESC(period_us, "timer period in microseconds");

static unsigned int mode_soft;
module_param(mode_soft, uint, 0444);
MODULE_PARM_DESC(mode_soft, "1: expire in HRTIMER_SOFTIRQ instead of hard irq");

static struct hrtimer probe;
static u64 count, overruns, sum_late_ns, max_late_ns;
static int last_hardirq;

// ANCHOR: callback
static enum hrtimer_restart probe_fn(struct hrtimer *t)
{
	ktime_t now = ktime_get();
	u64 late = ktime_to_ns(ktime_sub(now, hrtimer_get_expires(t)));

	count++;
	sum_late_ns += late;
	if (late > max_late_ns)
		max_late_ns = late;
	last_hardirq = in_hardirq() ? 1 : 0;	// in_hardirq() returns a preempt_count mask

	// Move the expiry forward by whole periods; >1 means periods were missed.
	overruns += hrtimer_forward(t, now, us_to_ktime(period_us)) - 1;
	return HRTIMER_RESTART;
}
// ANCHOR_END: callback

// ANCHOR: init
static int __init hrprobe_init(void)
{
	enum hrtimer_mode mode = mode_soft ? HRTIMER_MODE_REL_SOFT : HRTIMER_MODE_REL_HARD;

	hrtimer_setup(&probe, probe_fn, CLOCK_MONOTONIC, mode);
	hrtimer_start(&probe, us_to_ktime(period_us), mode);
	pr_info("hrprobe: period %u us, %s mode\n", period_us, mode_soft ? "soft" : "hard");
	return 0;
}

static void __exit hrprobe_exit(void)
{
	hrtimer_cancel(&probe);
	pr_info("hrprobe: %llu expiries, late avg %llu ns max %llu ns, overruns %llu, hardirq %d\n",
		count, count ? sum_late_ns / count : 0, max_late_ns, overruns, last_hardirq);
}
// ANCHOR_END: init

module_init(hrprobe_init);
module_exit(hrprobe_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Measure hrtimer expiry latency");
