// sysdef_demo.c - kernel code that only exists to show how SYSCALL_DEFINE3()
// expands. It is preprocessed by kbuild, never linked or loaded: a module
// cannot add entries to the syscall table. See build/sysdef_demo.i.
#include <linux/module.h>
#include <linux/syscalls.h>

// ANCHOR: def
SYSCALL_DEFINE3(demo, unsigned int, fd, const char __user *, buf, size_t, count)
{
	return fd + count;
}
// ANCHOR_END: def

static int __init sysdef_demo_init(void)
{
	return 0;
}
module_init(sysdef_demo_init);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("SYSCALL_DEFINE expansion demo");
