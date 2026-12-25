// SPDX-License-Identifier: GPL-2.0
/* A minimal module: its .ko is an ELF relocatable file linked by the kernel. */
#include <linux/module.h>
#include <linux/jiffies.h>

static int __init relmod_init(void)
{
	pr_info("relmod: loaded, jiffies=%lu\n", jiffies);
	return 0;
}

static void __exit relmod_exit(void)
{
	pr_info("relmod: unloaded\n");
}

module_init(relmod_init);
module_exit(relmod_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Relocations in a kernel module");
