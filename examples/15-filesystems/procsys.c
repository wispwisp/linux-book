// SPDX-License-Identifier: GPL-2.0
/*
 * procsys: one kernel variable seen through procfs and sysfs.
 *
 *   /proc/ch15/squares   seq_file: "n n*n" for n = 0 .. count-1
 *   /proc/ch15/count     read/write the count (proc_ops)
 *   /sys/kernel/ch15/count   the same count as a sysfs attribute
 */
#include <linux/kobject.h>
#include <linux/module.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/sysfs.h>
#include <linux/uaccess.h>

static unsigned long count = 5;          /* the shared variable */
static struct proc_dir_entry *dir;
static struct kobject *kobj;

// ANCHOR: seq
/* seq_file iterator: the position is the number itself */
static void *sq_start(struct seq_file *m, loff_t *pos)
{
	pr_info("ch15: start pos=%lld\n", *pos);
	return *pos < READ_ONCE(count) ? pos : NULL;
}

static void *sq_next(struct seq_file *m, void *v, loff_t *pos)
{
	++*pos;
	return *pos < READ_ONCE(count) ? pos : NULL;
}

static void sq_stop(struct seq_file *m, void *v)
{
	pr_info("ch15: stop\n");
}

static int sq_show(struct seq_file *m, void *v)
{
	loff_t n = *(loff_t *)v;

	seq_printf(m, "%lld %lld\n", n, n * n);
	return 0;
}

static const struct seq_operations sq_ops = {
	.start = sq_start,
	.next  = sq_next,
	.stop  = sq_stop,
	.show  = sq_show,
};
// ANCHOR_END: seq

// ANCHOR: count
/* /proc/ch15/count: plain proc_ops with our own read and write */
static ssize_t count_read(struct file *f, char __user *buf, size_t len, loff_t *ppos)
{
	char tmp[24];
	int n = scnprintf(tmp, sizeof(tmp), "%lu\n", READ_ONCE(count));

	return simple_read_from_buffer(buf, len, ppos, tmp, n);
}

static ssize_t count_write(struct file *f, const char __user *buf, size_t len,
			   loff_t *ppos)
{
	unsigned long v;
	int err = kstrtoul_from_user(buf, len, 10, &v);

	if (err)
		return err;
	WRITE_ONCE(count, v);
	return len;
}

static const struct proc_ops count_ops = {
	.proc_read  = count_read,
	.proc_write = count_write,
	.proc_lseek = default_llseek,
};
// ANCHOR_END: count

// ANCHOR: sysfs
/* /sys/kernel/ch15/count: one value per file, show() fills a page */
static ssize_t count_show(struct kobject *k, struct kobj_attribute *a, char *buf)
{
	return sysfs_emit(buf, "%lu\n", READ_ONCE(count));
}

static ssize_t count_store(struct kobject *k, struct kobj_attribute *a,
			   const char *buf, size_t len)
{
	unsigned long v;
	int err = kstrtoul(buf, 10, &v);

	if (err)
		return err;
	WRITE_ONCE(count, v);
	return len;
}

static struct kobj_attribute count_attr = __ATTR_RW(count);
// ANCHOR_END: sysfs

// ANCHOR: init
static int __init procsys_init(void)
{
	int err;

	dir = proc_mkdir("ch15", NULL);
	if (!dir)
		return -ENOMEM;
	if (!proc_create_seq("squares", 0444, dir, &sq_ops) ||
	    !proc_create("count", 0644, dir, &count_ops)) {
		err = -ENOMEM;
		goto out_proc;
	}

	kobj = kobject_create_and_add("ch15", kernel_kobj);
	if (!kobj) {
		err = -ENOMEM;
		goto out_proc;
	}
	err = sysfs_create_file(kobj, &count_attr.attr);
	if (err)
		goto out_kobj;
	return 0;

out_kobj:
	kobject_put(kobj);
out_proc:
	proc_remove(dir);
	return err;
}

static void __exit procsys_exit(void)
{
	kobject_put(kobj);              /* removes the directory and the file */
	proc_remove(dir);               /* removes the whole subtree */
}
// ANCHOR_END: init

module_init(procsys_init);
module_exit(procsys_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Chapter 15: procfs and sysfs files backed by a variable");
