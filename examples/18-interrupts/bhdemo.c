// bhdemo: run a callback in each deferred-work context and report the
// context it ran in: preempt_count, CPU, current task.
//
// Chain: module init -> hrtimer (hard interrupt) -> tasklet, timer_list,
// BH work, per-CPU work, unbound work. With storm=N the hrtimer starts only
// a tasklet that re-schedules itself N times and burns 200 us per run, which
// pushes the TASKLET softirq out of interrupt exit into ksoftirqd. The other
// items are skipped in this mode: waking a kworker on this CPU would set
// need_resched() and cut softirq processing after the first pass.
#include <linux/module.h>
#include <linux/hrtimer.h>
#include <linux/timer.h>
#include <linux/interrupt.h>
#include <linux/workqueue.h>
#include <linux/sched.h>
#include <linux/delay.h>

static int storm;
module_param(storm, int, 0444);
MODULE_PARM_DESC(storm, "number of self-rescheduling tasklet runs");

static struct hrtimer hrt;
static struct timer_list tl;
static struct tasklet_struct tasklet, storm_tasklet;
static struct work_struct bh_work, pcpu_work, unbound_work;
static int storm_left, storm_in_ksoftirqd;

// ANCHOR: report
static void report(const char *what)
{
	pr_info("bhdemo: %-8s cpu=%u pc=0x%08x hardirq=%d softirq=%d task=%d %s/%d\n",
		what, raw_smp_processor_id(), preempt_count(),
		!!in_hardirq(), !!in_serving_softirq(), !!in_task(),
		current->comm, current->pid);
}
// ANCHOR_END: report

static void tasklet_fn(struct tasklet_struct *t)
{
	report("tasklet");
}

static void storm_fn(struct tasklet_struct *t)
{
	int run = storm - storm_left + 1;

	if (strncmp(current->comm, "ksoftirqd/", 10) == 0) {
		if (!storm_in_ksoftirqd++)
			pr_info("bhdemo: storm run %d is the first one in %s\n",
				run, current->comm);
	}
	udelay(200);
	if (--storm_left > 0)
		tasklet_schedule(t);
	else
		pr_info("bhdemo: storm done: %d runs, %d of them in ksoftirqd\n",
			storm, storm_in_ksoftirqd);
}

static void timer_fn(struct timer_list *t)
{
	report("timer");
}

static void bh_work_fn(struct work_struct *w)
{
	report("bh_work");
}

static void pcpu_work_fn(struct work_struct *w)
{
	report("work");
	msleep(10);		// allowed: a worker is an ordinary task
	report("work+10ms");
}

static void unbound_work_fn(struct work_struct *w)
{
	report("unbound");
}

static enum hrtimer_restart hrt_fn(struct hrtimer *t)
{
	report("hrtimer");
	if (storm > 0) {
		storm_left = storm;
		tasklet_schedule(&storm_tasklet);
		return HRTIMER_NORESTART;
	}
	tasklet_schedule(&tasklet);
	mod_timer(&tl, jiffies + 1);
	queue_work(system_bh_wq, &bh_work);
	queue_work(system_percpu_wq, &pcpu_work);
	queue_work(system_dfl_wq, &unbound_work);
	return HRTIMER_NORESTART;
}

static int __init bhdemo_init(void)
{
	report("init");
	tasklet_setup(&tasklet, tasklet_fn);
	tasklet_setup(&storm_tasklet, storm_fn);
	timer_setup(&tl, timer_fn, 0);
	INIT_WORK(&bh_work, bh_work_fn);
	INIT_WORK(&pcpu_work, pcpu_work_fn);
	INIT_WORK(&unbound_work, unbound_work_fn);
	hrtimer_setup(&hrt, hrt_fn, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
	hrtimer_start(&hrt, ms_to_ktime(1), HRTIMER_MODE_REL);
	return 0;
}

static void __exit bhdemo_exit(void)
{
	hrtimer_cancel(&hrt);
	timer_delete_sync(&tl);
	tasklet_kill(&tasklet);
	storm_left = 0;
	tasklet_kill(&storm_tasklet);
	cancel_work_sync(&bh_work);
	cancel_work_sync(&pcpu_work);
	cancel_work_sync(&unbound_work);
}

module_init(bhdemo_init);
module_exit(bhdemo_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Where deferred work runs: hrtimer, softirq, tasklet, workqueue");
