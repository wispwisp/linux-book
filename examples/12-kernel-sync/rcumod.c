// rcumod.c - an RCU-protected list: reader threads walk it under
// rcu_read_lock(), one updater replaces elements and frees the old ones
// with kfree_rcu() or after synchronize_rcu().
// Usage: insmod rcumod.ko readers=4 seconds=5
#include <linux/module.h>
#include <linux/kthread.h>
#include <linux/rculist.h>
#include <linux/slab.h>
#include <linux/delay.h>
#include <linux/ktime.h>

static int readers = 4;
module_param(readers, int, 0444);
static int seconds = 5;
module_param(seconds, int, 0444);

struct item {
	struct list_head node;
	int key;
	long value;             /* always key * 1000 + version */
	long version;
	struct rcu_head rcu;
};

#define NITEMS 16

static LIST_HEAD(items);
static DEFINE_SPINLOCK(items_lock);     /* serialises updaters only */
static struct task_struct *reader_task[64];
static struct task_struct *updater_task;
static atomic_long_t reads, bad_reads;

// ANCHOR: reader
static int reader_fn(void *arg)
{
	while (!kthread_should_stop()) {
		struct item *it;

		rcu_read_lock();
		list_for_each_entry_rcu(it, &items, node) {
			long v = READ_ONCE(it->value);

			if (v != it->key * 1000L + READ_ONCE(it->version))
				atomic_long_inc(&bad_reads);
		}
		rcu_read_unlock();
		atomic_long_inc(&reads);
		cond_resched();
	}
	return 0;
}
// ANCHOR_END: reader

// ANCHOR: updater
static int updater_fn(void *arg)
{
	long version = 1, sync_calls = 0;
	u64 sync_ns = 0;

	while (!kthread_should_stop()) {
		int key = version % NITEMS;
		struct item *old = NULL, *it, *newp;

		newp = kmalloc(sizeof(*newp), GFP_KERNEL);
		if (!newp)
			break;
		newp->key = key;
		newp->version = version;
		newp->value = key * 1000L + version;

		spin_lock(&items_lock);
		list_for_each_entry(it, &items, node) {
			if (it->key == key) {
				old = it;
				break;
			}
		}
		if (old)
			list_replace_rcu(&old->node, &newp->node);
		else
			list_add_rcu(&newp->node, &items);
		spin_unlock(&items_lock);

		if (old) {
			if (version % 100 == 0) {
				/* now and then wait for a grace period synchronously */
				u64 t = ktime_get_ns();

				synchronize_rcu();
				sync_ns += ktime_get_ns() - t;
				sync_calls++;
				kfree(old);
			} else {
				kfree_rcu(old, rcu);
			}
		}
		version++;
		usleep_range(50, 100);
	}
	pr_info("rcumod: updates=%ld synchronize_rcu() avg=%llu us\n",
		version - 1, sync_calls ? sync_ns / sync_calls / 1000 : 0);
	return 0;
}
// ANCHOR_END: updater

static int __init rcumod_init(void)
{
	int i;

	if (readers < 1 || readers > 64)
		return -EINVAL;
	for (i = 0; i < readers; i++) {
		reader_task[i] = kthread_run(reader_fn, NULL, "rcumod-r/%d", i);
		if (IS_ERR(reader_task[i]))
			reader_task[i] = NULL;
	}
	updater_task = kthread_run(updater_fn, NULL, "rcumod-w");
	msleep(seconds * 1000);
	if (!IS_ERR(updater_task))
		kthread_stop(updater_task);
	for (i = 0; i < readers; i++)
		if (reader_task[i])
			kthread_stop(reader_task[i]);
	pr_info("rcumod: readers=%d list walks=%ld bad=%ld\n",
		readers, atomic_long_read(&reads), atomic_long_read(&bad_reads));
	return 0;
}

static void __exit rcumod_exit(void)
{
	struct item *it, *tmp;

	list_for_each_entry_safe(it, tmp, &items, node) {
		list_del(&it->node);
		kfree(it);
	}
	/*
	 * Objects queued by kfree_rcu() are freed by core kernel code,
	 * not by a callback in this module, so unloading need not wait for them.
	 */
}

module_init(rcumod_init);
module_exit(rcumod_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("RCU-protected list with readers and an updater");
