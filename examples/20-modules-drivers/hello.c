// SPDX-License-Identifier: GPL-2.0
// hello: the smallest useful module. It takes parameters, looks at its own
// struct module and exports a function that another module (hellouser)
// calls, which makes the dependency visible to depmod, modinfo and lsmod.
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/moduleparam.h>

// ANCHOR: params
static char *whom = "world";
module_param(whom, charp, 0644);
MODULE_PARM_DESC(whom, "Whom to greet");

static int ids[4];
static int nids;
module_param_array(ids, int, &nids, 0444);
MODULE_PARM_DESC(ids, "Up to four integers");
// ANCHOR_END: params

static atomic_t greetings = ATOMIC_INIT(0);

// ANCHOR: export
// Callable from other modules; the GPL variant requires a GPL user.
int hello_greet(const char *from)
{
	pr_info("hello: greeting #%d from %s to %s\n",
		atomic_inc_return(&greetings), from, whom);
	return atomic_read(&greetings);
}
EXPORT_SYMBOL_GPL(hello_greet);
// ANCHOR_END: export

// ANCHOR: init
static const char *const state_names[] = {
	[MODULE_STATE_LIVE] = "LIVE", [MODULE_STATE_COMING] = "COMING",
	[MODULE_STATE_GOING] = "GOING", [MODULE_STATE_UNFORMED] = "UNFORMED",
};

static int __init hello_init(void)
{
	int i;

	pr_info("hello: init, module \"%s\" state %s refcnt %d\n",
		THIS_MODULE->name, state_names[THIS_MODULE->state],
		module_refcount(THIS_MODULE));
	for (i = 0; i < nids; i++)
		pr_info("hello: ids[%d] = %d\n", i, ids[i]);
	hello_greet("init");
	return 0;
}

static void __exit hello_exit(void)
{
	pr_info("hello: exit, state %s, %d greetings\n",
		state_names[THIS_MODULE->state], atomic_read(&greetings));
}
// ANCHOR_END: init

module_init(hello_init);
module_exit(hello_exit);
MODULE_LICENSE("GPL");
MODULE_AUTHOR("Linux Internals book");
MODULE_DESCRIPTION("Chapter 20: parameters, state and an exported symbol");
