// SPDX-License-Identifier: GPL-2.0
// hellouser: calls hello_greet() exported by the hello module. The
// unresolved symbol makes modpost record "depends: hello" in .modinfo.
#include <linux/module.h>

int hello_greet(const char *from);

static int __init hellouser_init(void)
{
	hello_greet(KBUILD_MODNAME);
	return 0;
}

static void __exit hellouser_exit(void)
{
}

module_init(hellouser_init);
module_exit(hellouser_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Chapter 20: a module that depends on hello");
