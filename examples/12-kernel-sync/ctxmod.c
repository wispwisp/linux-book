// ctxmod.c - print preempt_count() and the execution context in different places.
#include <linux/module.h>
#include <linux/hrtimer.h>
#include <linux/timer.h>
#include <linux/spinlock.h>
#include <linux/completion.h>
#include <linux/irqflags.h>

static DEFINE_SPINLOCK(demo_lock);
static struct timer_list demo_timer;
static struct hrtimer demo_hrtimer;
static DECLARE_COMPLETION(timer_done);
static DECLARE_COMPLETION(hrtimer_done);

static void report(const char *where)
{
	pr_info("ctxmod: %-20s pc=0x%05x task=%d hardirq=%d softirq=%d irqs_off=%d\n",
		where, preempt_count(), !!in_task(), !!in_hardirq(),
		!!in_serving_softirq(), !!irqs_disabled());
}

/* timer_list callbacks run from the TIMER_SOFTIRQ handler */
static void demo_timer_fn(struct timer_list *t)
{
	report("timer_list callback");
	complete(&timer_done);
}

/* hrtimer callbacks run in hard interrupt context by default */
static enum hrtimer_restart demo_hrtimer_fn(struct hrtimer *t)
{
	report("hrtimer callback");
	complete(&hrtimer_done);
	return HRTIMER_NORESTART;
}

static int __init ctxmod_init(void)
{
	unsigned long flags;

	report("module init");

	preempt_disable();
	report("preempt_disable");
	preempt_enable();

	spin_lock(&demo_lock);
	report("spin_lock");
	spin_unlock(&demo_lock);

	spin_lock_bh(&demo_lock);
	report("spin_lock_bh");
	spin_unlock_bh(&demo_lock);

	spin_lock_irqsave(&demo_lock, flags);
	report("spin_lock_irqsave");
	spin_unlock_irqrestore(&demo_lock, flags);

	timer_setup(&demo_timer, demo_timer_fn, 0);
	mod_timer(&demo_timer, jiffies + 1);
	wait_for_completion(&timer_done);

	hrtimer_setup(&demo_hrtimer, demo_hrtimer_fn, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
	hrtimer_start(&demo_hrtimer, ns_to_ktime(1000000), HRTIMER_MODE_REL);
	wait_for_completion(&hrtimer_done);
	return 0;
}

static void __exit ctxmod_exit(void)
{
	timer_delete_sync(&demo_timer);
	hrtimer_cancel(&demo_hrtimer);
}

module_init(ctxmod_init);
module_exit(ctxmod_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Show preempt_count in different execution contexts");
