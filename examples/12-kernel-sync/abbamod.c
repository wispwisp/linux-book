// abbamod.c - take two mutexes in opposite orders, one after the other.
// Nothing deadlocks here, but on a kernel with CONFIG_PROVE_LOCKING
// lockdep reports the AB-BA order as a possible deadlock.
#include <linux/module.h>
#include <linux/mutex.h>

static DEFINE_MUTEX(lock_a);
static DEFINE_MUTEX(lock_b);

static void take_a_then_b(void)
{
	mutex_lock(&lock_a);
	mutex_lock(&lock_b);            /* records the dependency lock_a -> lock_b */
	mutex_unlock(&lock_b);
	mutex_unlock(&lock_a);
}

static void take_b_then_a(void)
{
	mutex_lock(&lock_b);
	mutex_lock(&lock_a);            /* lock_b -> lock_a closes a cycle */
	mutex_unlock(&lock_a);
	mutex_unlock(&lock_b);
}

static int __init abbamod_init(void)
{
	take_a_then_b();
	take_b_then_a();
	pr_info("abbamod: both orders done, no deadlock this time\n");
	return 0;
}

static void __exit abbamod_exit(void)
{
}

module_init(abbamod_init);
module_exit(abbamod_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("AB-BA lock order for lockdep to catch");
