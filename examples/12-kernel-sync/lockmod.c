// lockmod.c - several kernel threads increment one counter
// with no protection, with an atomic_t, under a spinlock or under a mutex.
// Usage: insmod lockmod.ko mode=none|atomic|spin|mutex threads=4 iters=1000000
#include <linux/module.h>
#include <linux/kthread.h>
#include <linux/completion.h>
#include <linux/spinlock.h>
#include <linux/mutex.h>
#include <linux/atomic.h>
#include <linux/ktime.h>

static char *mode = "none";
module_param(mode, charp, 0444);
static int threads = 4;
module_param(threads, int, 0444);
static int iters = 1000000;
module_param(iters, int, 0444);

static long plain_counter;
static atomic_long_t atomic_counter = ATOMIC_LONG_INIT(0);
static DEFINE_SPINLOCK(counter_spin);
static DEFINE_MUTEX(counter_mutex);
static atomic_t running;
static DECLARE_COMPLETION(all_done);
static struct task_struct *tasks[64];

// ANCHOR: worker
static int worker(void *arg)
{
	int i;

	for (i = 0; i < iters; i++) {
		if (!strcmp(mode, "atomic")) {
			atomic_long_inc(&atomic_counter);
		} else if (!strcmp(mode, "spin")) {
			spin_lock(&counter_spin);
			plain_counter++;
			spin_unlock(&counter_spin);
		} else if (!strcmp(mode, "mutex")) {
			mutex_lock(&counter_mutex);
			plain_counter++;
			mutex_unlock(&counter_mutex);
		} else {
			/* a data race on purpose: load, add, store */
			WRITE_ONCE(plain_counter, READ_ONCE(plain_counter) + 1);
		}
	}
	if (atomic_dec_and_test(&running))
		complete(&all_done);
	return 0;
}
// ANCHOR_END: worker

static int __init lockmod_init(void)
{
	ktime_t start;
	long result;
	int i;

	if (threads < 1 || threads > 64)
		return -EINVAL;
	atomic_set(&running, threads);
	start = ktime_get();
	for (i = 0; i < threads; i++) {
		tasks[i] = kthread_run(worker, NULL, "lockmod/%d", i);
		if (IS_ERR(tasks[i])) {
			tasks[i] = NULL;
			if (atomic_dec_and_test(&running))
				complete(&all_done);
			continue;
		}
		/* keep task_struct alive: the thread may exit before kthread_stop() */
		get_task_struct(tasks[i]);
	}
	wait_for_completion(&all_done);

	result = !strcmp(mode, "atomic") ? atomic_long_read(&atomic_counter) : plain_counter;
	pr_info("lockmod: mode=%s threads=%d expected=%ld got=%ld time=%lld us\n",
		mode, threads, (long)threads * iters, result,
		ktime_us_delta(ktime_get(), start));

	/*
	 * A worker may still be returning from worker() after complete().
	 * kthread_stop() waits until it has left the module code for good.
	 */
	for (i = 0; i < threads; i++) {
		if (!tasks[i])
			continue;
		kthread_stop(tasks[i]);
		put_task_struct(tasks[i]);
	}
	return 0;
}

static void __exit lockmod_exit(void)
{
}

module_init(lockmod_init);
module_exit(lockmod_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Shared counter with different kinds of protection");
