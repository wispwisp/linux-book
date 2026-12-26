// SPDX-License-Identifier: GPL-2.0
// proclog: a /proc interface. Writing a line to /proc/proclog appends it
// to an in-kernel list; reading the file prints the list through seq_file,
// one record per show() call, with a sequence number for every line.
#include <linux/list.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/slab.h>
#include <linux/uaccess.h>

#define PROCLOG_LINE 128

struct entry {
	struct list_head node;
	unsigned int seq;
	char text[PROCLOG_LINE];
};

static LIST_HEAD(entries);
static DEFINE_MUTEX(entries_lock);
static unsigned int next_seq;
static struct proc_dir_entry *pde;

// ANCHOR: seq
// start/next/stop iterate over the list; *pos is the index of the record.
// Record 0 is the list head itself and prints the header line.
static void *pl_start(struct seq_file *m, loff_t *pos)
{
	mutex_lock(&entries_lock);	/* released in pl_stop() */
	return seq_list_start_head(&entries, *pos);
}

static void *pl_next(struct seq_file *m, void *v, loff_t *pos)
{
	return seq_list_next(v, &entries, pos);
}

static void pl_stop(struct seq_file *m, void *v)
{
	mutex_unlock(&entries_lock);
}

static int pl_show(struct seq_file *m, void *v)
{
	struct entry *e;

	if (v == &entries) {		/* the head: header record */
		seq_printf(m, "# %u lines written\n", next_seq);
		return 0;
	}
	e = list_entry(v, struct entry, node);
	seq_printf(m, "%4u %s\n", e->seq, e->text);
	return 0;
}

static const struct seq_operations pl_seq_ops = {
	.start	= pl_start,
	.next	= pl_next,
	.stop	= pl_stop,
	.show	= pl_show,
};
// ANCHOR_END: seq

// ANCHOR: write
static ssize_t pl_write(struct file *file, const char __user *buf,
			size_t count, loff_t *ppos)
{
	struct entry *e;
	size_t n = min_t(size_t, count, PROCLOG_LINE - 1);

	if (!count)
		return 0;
	e = kzalloc(sizeof(*e), GFP_KERNEL);
	if (!e)
		return -ENOMEM;
	if (copy_from_user(e->text, buf, n)) {
		kfree(e);
		return -EFAULT;
	}
	e->text[n] = '\0';
	strim(e->text);			/* drop the trailing newline of echo */
	mutex_lock(&entries_lock);
	e->seq = next_seq++;
	list_add_tail(&e->node, &entries);
	mutex_unlock(&entries_lock);
	return count;			/* the rest of a long line is discarded */
}
// ANCHOR_END: write

// ANCHOR: ops
static int pl_open(struct inode *inode, struct file *file)
{
	return seq_open(file, &pl_seq_ops);
}

static const struct proc_ops pl_proc_ops = {
	.proc_open	= pl_open,
	.proc_read_iter	= seq_read_iter,
	.proc_lseek	= seq_lseek,
	.proc_release	= seq_release,
	.proc_write	= pl_write,
};

static int __init proclog_init(void)
{
	pde = proc_create("proclog", 0666, NULL, &pl_proc_ops);
	return pde ? 0 : -ENOMEM;
}
// ANCHOR_END: ops

static void __exit proclog_exit(void)
{
	struct entry *e, *tmp;

	// After proc_remove() returns no reader or writer is inside our code.
	proc_remove(pde);
	list_for_each_entry_safe(e, tmp, &entries, node)
		kfree(e);
}

module_init(proclog_init);
module_exit(proclog_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Chapter 20: /proc file with seq_file and write");
