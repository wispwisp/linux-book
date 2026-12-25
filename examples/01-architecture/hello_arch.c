// SPDX-License-Identifier: GPL-2.0
/*
 * A minimal kernel module: it shows in whose context module_init() and
 * module_exit() run, and that module code lives in the kernel address space.
 */
// ANCHOR: all
#include <linux/module.h>
#include <linux/init.h>
#include <linux/sched.h>
#include <linux/preempt.h>

static int answer = 42;
module_param(answer, int, 0644);
MODULE_PARM_DESC(answer, "A number shown in /sys/module/hello_arch/parameters");

static int __init hello_arch_init(void)
{
	/* insmod's own task executes the init function, in process context. */
	pr_info("hello_arch: loaded by \"%s\" (pid %d), in_task()=%d\n",
		current->comm, task_pid_nr(current), in_task() ? 1 : 0);
	pr_info("hello_arch: init function at %px, kernel stack size %lu\n",
		hello_arch_init, THREAD_SIZE);
	pr_info("hello_arch: answer=%d\n", answer);
	return 0;
}

static void __exit hello_arch_exit(void)
{
	pr_info("hello_arch: unloaded by \"%s\" (pid %d)\n",
		current->comm, task_pid_nr(current));
}

module_init(hello_arch_init);
module_exit(hello_arch_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Chapter 01: where module code runs");
// ANCHOR_END: all
