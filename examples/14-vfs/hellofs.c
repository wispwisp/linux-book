// SPDX-License-Identifier: GPL-2.0
// hellofs.c: a tiny file system built on libfs helpers.
// Three files in the root: "hello" (read-only text), "opens" (how many
// times files of this instance were opened) and "note" (64 bytes to write).
#include <linux/fs.h>
#include <linux/fs_context.h>
#include <linux/module.h>
#include <linux/mutex.h>

#define HELLOFS_MAGIC 0x48454c4f	/* "HELO" */
#define NOTE_SIZE 64

// Per-superblock data: every mount -t hellofs gets its own copy.
struct hellofs_info {
	atomic_t opens;
	struct mutex lock;
	char note[NOTE_SIZE];
	size_t note_len;
};

static struct hellofs_info *HFS(struct inode *inode)
{
	return inode->i_sb->s_fs_info;
}

// ANCHOR: fops
// ->open: called from do_dentry_open() for every open() of our files.
static int hellofs_open(struct inode *inode, struct file *file)
{
	atomic_inc(&HFS(inode)->opens);
	pr_info("hellofs: open ino=%lu by pid %d\n", inode->i_ino, current->pid);
	return 0;
}

static ssize_t hello_read(struct file *file, char __user *buf, size_t count,
			  loff_t *ppos)
{
	static const char text[] = "hello from hellofs\n";

	// Copies the part of text that starts at *ppos and moves *ppos.
	return simple_read_from_buffer(buf, count, ppos, text, sizeof(text) - 1);
}

static ssize_t opens_read(struct file *file, char __user *buf, size_t count,
			  loff_t *ppos)
{
	char tmp[32];
	int len = snprintf(tmp, sizeof(tmp), "%d\n",
			   atomic_read(&HFS(file_inode(file))->opens));

	return simple_read_from_buffer(buf, count, ppos, tmp, len);
}

static ssize_t note_read(struct file *file, char __user *buf, size_t count,
			 loff_t *ppos)
{
	struct hellofs_info *hi = HFS(file_inode(file));
	ssize_t ret;

	mutex_lock(&hi->lock);
	ret = simple_read_from_buffer(buf, count, ppos, hi->note, hi->note_len);
	mutex_unlock(&hi->lock);
	return ret;
}

static ssize_t note_write(struct file *file, const char __user *buf,
			  size_t count, loff_t *ppos)
{
	struct hellofs_info *hi = HFS(file_inode(file));
	ssize_t ret;

	mutex_lock(&hi->lock);
	ret = simple_write_to_buffer(hi->note, NOTE_SIZE, ppos, buf, count);
	if (ret > 0 && *ppos > hi->note_len)
		hi->note_len = *ppos;
	mutex_unlock(&hi->lock);
	return ret;
}

static const struct file_operations hello_fops = {
	.owner	= THIS_MODULE,
	.open	= hellofs_open,
	.read	= hello_read,
	.llseek	= default_llseek,
};

static const struct file_operations opens_fops = {
	.owner	= THIS_MODULE,
	.open	= hellofs_open,
	.read	= opens_read,
	.llseek	= default_llseek,
};

static const struct file_operations note_fops = {
	.owner	= THIS_MODULE,
	.open	= hellofs_open,
	.read	= note_read,
	.write	= note_write,
	.llseek	= default_llseek,
};
// ANCHOR_END: fops

// ANCHOR: super
// Builds the root directory and the three files (inode numbers 2, 3, 4).
static int hellofs_fill_super(struct super_block *sb, struct fs_context *fc)
{
	static const struct tree_descr files[] = {
		[2] = { "hello", &hello_fops, 0444 },
		{ "opens", &opens_fops, 0444 },
		{ "note", &note_fops, 0644 },
		{ "" },
	};
	struct hellofs_info *hi;

	hi = kzalloc(sizeof(*hi), GFP_KERNEL);
	if (!hi)
		return -ENOMEM;
	mutex_init(&hi->lock);
	sb->s_fs_info = hi;
	return simple_fill_super(sb, HELLOFS_MAGIC, files);
}

static int hellofs_get_tree(struct fs_context *fc)
{
	// A new superblock with an anonymous device number for every mount.
	return get_tree_nodev(fc, hellofs_fill_super);
}

static const struct fs_context_operations hellofs_context_ops = {
	.get_tree = hellofs_get_tree,
};

static int hellofs_init_fs_context(struct fs_context *fc)
{
	fc->ops = &hellofs_context_ops;
	return 0;
}

static void hellofs_kill_sb(struct super_block *sb)
{
	struct hellofs_info *hi = sb->s_fs_info;

	kill_anon_super(sb);
	kfree(hi);
}

static struct file_system_type hellofs_type = {
	.owner		 = THIS_MODULE,
	.name		 = "hellofs",
	.init_fs_context = hellofs_init_fs_context,
	.kill_sb	 = hellofs_kill_sb,
};
// ANCHOR_END: super

static int __init hellofs_init(void)
{
	return register_filesystem(&hellofs_type);
}

static void __exit hellofs_exit(void)
{
	unregister_filesystem(&hellofs_type);
}

module_init(hellofs_init);
module_exit(hellofs_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Minimal file system for the VFS chapter");
MODULE_ALIAS_FS("hellofs");
