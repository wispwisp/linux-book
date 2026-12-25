// SPDX-License-Identifier: GPL-2.0
/*
 * hello_mod.c - the smallest useful kernel module: it proves that
 * the headers in /lib/modules/$(uname -r)/build match the running kernel.
 */
// ANCHOR: mod
#include <linux/init.h>
#include <linux/module.h>
#include <linux/printk.h>
#include <linux/sched.h>
#include <linux/utsname.h>

static int __init hello_init(void)
{
	/* current is the task that runs insmod, i.e. the init_module() caller */
	pr_info("hello_mod: loaded into %s by %s (pid %d)\n",
		init_utsname()->release, current->comm, task_pid_nr(current));
	return 0;
}

static void __exit hello_exit(void)
{
	pr_info("hello_mod: unloaded\n");
}

module_init(hello_init);
module_exit(hello_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Environment check for the book examples");
// ANCHOR_END: mod
