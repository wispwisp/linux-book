// SPDX-License-Identifier: GPL-2.0
/*
 * kp_demo.c - a kprobe and a kretprobe on kernel_clone(): count new tasks
 * and print who created them and what PID the child got.
 */
#include <linux/module.h>
#include <linux/kprobes.h>
#include <linux/sched.h>
#include <linux/atomic.h>

static atomic_t hits = ATOMIC_INIT(0);

// ANCHOR: pre
/* Runs from the int3 (or optimized jump) at the first instruction. */
static int pre(struct kprobe *p, struct pt_regs *regs)
{
	atomic_inc(&hits);
	return 0;	/* 0: go on and execute the probed instruction */
}

static struct kprobe kp = {
	.symbol_name	= "kernel_clone",
	.pre_handler	= pre,
};
// ANCHOR_END: pre

// ANCHOR: ret
/* Runs when kernel_clone() returns: the return address was hijacked. */
static int ret(struct kretprobe_instance *ri, struct pt_regs *regs)
{
	pr_info("kp_demo: %s[%d] kernel_clone() = %ld\n",
		current->comm, current->pid, regs_return_value(regs));
	return 0;
}

static struct kretprobe krp = {
	.kp.symbol_name	= "kernel_clone",
	.handler	= ret,
	.maxactive	= 16,	/* concurrent calls we can track */
};
// ANCHOR_END: ret

static int __init kp_demo_init(void)
{
	int err = register_kprobe(&kp);

	if (err)
		return err;
	err = register_kretprobe(&krp);
	if (err) {
		unregister_kprobe(&kp);
		return err;
	}
	pr_info("kp_demo: kprobe at %pS (%px)\n", kp.addr, kp.addr);
	return 0;
}

static void __exit kp_demo_exit(void)
{
	unregister_kretprobe(&krp);
	unregister_kprobe(&kp);
	pr_info("kp_demo: %d hits, %d missed returns\n",
		atomic_read(&hits), krp.nmissed);
}

module_init(kp_demo_init);
module_exit(kp_demo_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("kprobe and kretprobe on kernel_clone()");
