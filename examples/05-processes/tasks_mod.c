// SPDX-License-Identifier: GPL-2.0
// Walk the kernel's list of processes and print a few task_struct fields.
#include <linux/module.h>
#include <linux/sched.h>
#include <linux/sched/signal.h>
#include <linux/rcupdate.h>

static int max_tasks = 20;
module_param(max_tasks, int, 0444);
MODULE_PARM_DESC(max_tasks, "how many processes to print");

static int __init tasks_init(void)
{
	struct task_struct *p, *t;
	int n = 0, procs = 0, threads = 0;

	pr_info("tasks_mod: sizeof(task_struct)=%zu THREAD_SIZE=%lu\n",
		sizeof(struct task_struct), THREAD_SIZE);
	pr_info("tasks_mod: %6s %6s %6s %s %-8s %s\n",
		"PID", "TGID", "PPID", "S", "FLAGS", "COMM");

	rcu_read_lock();
	for_each_process(p) {		/* thread group leaders only */
		procs++;
		for_each_thread(p, t)
			threads++;
		if (n++ >= max_tasks)
			continue;
		pr_info("tasks_mod: %6d %6d %6d %c %08x %s\n",
			p->pid, p->tgid, rcu_dereference(p->real_parent)->tgid,
			task_state_to_char(p), p->flags, p->comm);
	}
	rcu_read_unlock();

	pr_info("tasks_mod: %d processes, %d threads\n", procs, threads);
	return 0;
}

static void __exit tasks_exit(void)
{
}

module_init(tasks_init);
module_exit(tasks_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Print the process list from task_struct");
