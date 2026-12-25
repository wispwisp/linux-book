// fakeirq: a software interrupt line with a threaded handler.
//
// The module allocates an irq_desc with the "dummy" irq_chip and the
// simple flow handler, requests it with request_threaded_irq() and then
// "fires" it from an hrtimer, which runs in hard interrupt context just
// like a device interrupt. The primary handler only counts and returns
// IRQ_WAKE_THREAD; the thread handler runs in the kernel thread
// irq/<N>-fakeirq and may sleep.
#include <linux/module.h>
#include <linux/irq.h>
#include <linux/interrupt.h>
#include <linux/hrtimer.h>
#include <linux/delay.h>
#include <linux/sched.h>

static int period_ms = 100;
module_param(period_ms, int, 0444);
MODULE_PARM_DESC(period_ms, "interval between fake interrupts");

static int thread_sleep_ms = 0;
module_param(thread_sleep_ms, int, 0444);
MODULE_PARM_DESC(thread_sleep_ms, "how long the thread handler sleeps");

static unsigned int irq;
static struct hrtimer hrt;
static atomic_t hard_count = ATOMIC_INIT(0), thread_count = ATOMIC_INIT(0);
static int dev_cookie;		// dev_id: identifies our action on the line

static irqreturn_t fake_hardirq(int irq, void *dev_id)
{
	int n = atomic_inc_return(&hard_count);

	if (n <= 3)
		pr_info("fakeirq: hard  #%d irq=%d cpu=%u pc=0x%08x %s/%d\n",
			n, irq, raw_smp_processor_id(), preempt_count(),
			current->comm, current->pid);
	return IRQ_WAKE_THREAD;
}

static irqreturn_t fake_thread(int irq, void *dev_id)
{
	int n = atomic_inc_return(&thread_count);

	if (n <= 3)
		pr_info("fakeirq: thread #%d irq=%d cpu=%u pc=0x%08x %s/%d prio=%d\n",
			n, irq, raw_smp_processor_id(), preempt_count(),
			current->comm, current->pid, current->rt_priority);
	if (thread_sleep_ms)
		msleep(thread_sleep_ms);
	return IRQ_HANDLED;
}

// ANCHOR: setup
static enum hrtimer_restart fire(struct hrtimer *t)
{
	generic_handle_irq_safe(irq);	// enters the flow handler of our line
	hrtimer_forward_now(t, ms_to_ktime(period_ms));
	return HRTIMER_RESTART;
}

static int __init fakeirq_init(void)
{
	int ret;

	ret = irq_alloc_desc(NUMA_NO_NODE);
	if (ret < 0)
		return ret;
	irq = ret;
	irq_set_chip_and_handler(irq, &dummy_irq_chip, handle_simple_irq);

	ret = request_threaded_irq(irq, fake_hardirq, fake_thread, 0,
				   "fakeirq", &dev_cookie);
	if (ret) {
		irq_free_desc(irq);
		return ret;
	}
	pr_info("fakeirq: got irq %u, firing every %d ms\n", irq, period_ms);
	hrtimer_setup(&hrt, fire, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
	hrtimer_start(&hrt, ms_to_ktime(period_ms), HRTIMER_MODE_REL);
	return 0;
}
// ANCHOR_END: setup

static void __exit fakeirq_exit(void)
{
	hrtimer_cancel(&hrt);
	free_irq(irq, &dev_cookie);	// waits for the thread and stops it
	irq_free_desc(irq);
	pr_info("fakeirq: %d hard interrupts, %d thread runs\n",
		atomic_read(&hard_count), atomic_read(&thread_count));
}

module_init(fakeirq_init);
module_exit(fakeirq_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("A software interrupt line with a threaded handler");
