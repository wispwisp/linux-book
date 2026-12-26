// SPDX-License-Identifier: GPL-2.0
// membuf: a character device driver. Every minor is a separate in-memory
// buffer of up to MEMBUF_MAX bytes with read, write, llseek and ioctl.
// The driver registers a device class, so the device core creates
// /sys/class/membuf/membufN, sends uevents and makes /dev/membufN.
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/fs.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include "membuf_ioctl.h"

#define MEMBUF_MAX 4096

static unsigned int ndevs = 2;
module_param(ndevs, uint, 0444);
MODULE_PARM_DESC(ndevs, "Number of membuf devices (minors)");

// ANCHOR: struct
struct membuf_dev {
	struct cdev cdev;		/* links the minor to our file_operations */
	struct mutex lock;		/* serializes all access to the fields below */
	size_t used;			/* bytes stored, the "file size" */
	size_t limit;			/* writes past this offset get -ENOSPC */
	struct membuf_stats stats;
	char data[MEMBUF_MAX];
};

static dev_t membuf_base;		/* first dev_t of our region */
static struct membuf_dev *devs;		/* array of ndevs devices */
// ANCHOR_END: struct

// ANCHOR: open
static int membuf_open(struct inode *inode, struct file *file)
{
	// i_cdev was set by chrdev_open(); it points into our membuf_dev.
	struct membuf_dev *m = container_of(inode->i_cdev, struct membuf_dev, cdev);

	file->private_data = m;
	mutex_lock(&m->lock);
	m->stats.opens++;
	// Like a regular file: O_TRUNC on a writable open drops the contents.
	if ((file->f_mode & FMODE_WRITE) && (file->f_flags & O_TRUNC))
		m->used = 0;
	mutex_unlock(&m->lock);
	return 0;
}

static int membuf_release(struct inode *inode, struct file *file)
{
	return 0;
}
// ANCHOR_END: open

// ANCHOR: read
static ssize_t membuf_read(struct file *file, char __user *buf,
			   size_t count, loff_t *ppos)
{
	struct membuf_dev *m = file->private_data;
	ssize_t ret = 0;

	mutex_lock(&m->lock);
	if (*ppos >= m->used)		/* at or past the end: EOF */
		goto out;
	count = min_t(size_t, count, m->used - *ppos);
	// copy_to_user() returns the number of bytes it could NOT copy.
	if (copy_to_user(buf, m->data + *ppos, count)) {
		ret = -EFAULT;
		goto out;
	}
	*ppos += count;
	m->stats.reads++;
	m->stats.bytes_read += count;
	ret = count;
out:
	mutex_unlock(&m->lock);
	return ret;
}
// ANCHOR_END: read

// ANCHOR: write
static ssize_t membuf_write(struct file *file, const char __user *buf,
			    size_t count, loff_t *ppos)
{
	struct membuf_dev *m = file->private_data;
	ssize_t ret;

	mutex_lock(&m->lock);
	if (file->f_flags & O_APPEND)
		*ppos = m->used;
	if (*ppos >= m->limit) {
		ret = -ENOSPC;
		goto out;
	}
	count = min_t(size_t, count, m->limit - *ppos);
	if (copy_from_user(m->data + *ppos, buf, count)) {
		ret = -EFAULT;
		goto out;
	}
	// pwrite() may start past the end: the hole reads back as zeros,
	// not as stale bytes left by earlier writes.
	if (*ppos > m->used)
		memset(m->data + m->used, 0, *ppos - m->used);
	*ppos += count;
	if (*ppos > m->used)
		m->used = *ppos;
	m->stats.writes++;
	m->stats.bytes_written += count;
	ret = count;
out:
	mutex_unlock(&m->lock);
	return ret;
}
// ANCHOR_END: write

static loff_t membuf_llseek(struct file *file, loff_t off, int whence)
{
	struct membuf_dev *m = file->private_data;
	loff_t ret;

	mutex_lock(&m->lock);
	// The stored data is the file size: SEEK_END is relative to it and
	// positions past it are rejected with -EINVAL.
	ret = fixed_size_llseek(file, off, whence, m->used);
	mutex_unlock(&m->lock);
	return ret;
}

// ANCHOR: ioctl
static long membuf_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct membuf_dev *m = file->private_data;
	void __user *uarg = (void __user *)arg;
	struct membuf_stats st;
	__u32 limit;

	if (_IOC_TYPE(cmd) != MEMBUF_IOC_MAGIC)
		return -ENOTTY;		/* not our command */

	switch (cmd) {
	case MEMBUF_IOC_CLEAR:
		mutex_lock(&m->lock);
		m->used = 0;
		mutex_unlock(&m->lock);
		return 0;
	case MEMBUF_IOC_GET_STATS:
		mutex_lock(&m->lock);
		st = m->stats;
		st.used = m->used;
		st.limit = m->limit;
		mutex_unlock(&m->lock);
		return copy_to_user(uarg, &st, sizeof(st)) ? -EFAULT : 0;
	case MEMBUF_IOC_SET_LIMIT:
		if (get_user(limit, (__u32 __user *)uarg))
			return -EFAULT;
		if (limit > MEMBUF_MAX)
			return -EINVAL;
		mutex_lock(&m->lock);
		m->limit = limit;
		if (m->used > limit)
			m->used = limit;
		mutex_unlock(&m->lock);
		return 0;
	}
	return -ENOTTY;
}
// ANCHOR_END: ioctl

// ANCHOR: fops
static const struct file_operations membuf_fops = {
	.owner		= THIS_MODULE,
	.open		= membuf_open,
	.release	= membuf_release,
	.read		= membuf_read,
	.write		= membuf_write,
	.llseek		= membuf_llseek,
	.unlocked_ioctl	= membuf_ioctl,
	.compat_ioctl	= compat_ptr_ioctl,
};
// ANCHOR_END: fops

// ANCHOR: sysfs
// Attributes of every device in the class: /sys/class/membuf/membufN/{used,limit}.
static ssize_t used_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct membuf_dev *m = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%zu\n", READ_ONCE(m->used));
}
static DEVICE_ATTR_RO(used);

static ssize_t limit_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct membuf_dev *m = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%zu\n", READ_ONCE(m->limit));
}

static ssize_t limit_store(struct device *dev, struct device_attribute *attr,
			   const char *buf, size_t count)
{
	struct membuf_dev *m = dev_get_drvdata(dev);
	unsigned int val;
	int err;

	err = kstrtouint(buf, 0, &val);	/* accepts "100\n", "0x40" */
	if (err)
		return err;
	if (val > MEMBUF_MAX)
		return -EINVAL;
	mutex_lock(&m->lock);
	m->limit = val;
	if (m->used > val)
		m->used = val;
	mutex_unlock(&m->lock);
	return count;			/* consumed the whole write */
}
static DEVICE_ATTR_RW(limit);

static struct attribute *membuf_attrs[] = {
	&dev_attr_used.attr,
	&dev_attr_limit.attr,
	NULL,
};
ATTRIBUTE_GROUPS(membuf);
// ANCHOR_END: sysfs

// ANCHOR: class
// Extra variable in every uevent of our devices; udev rules can match it.
static int membuf_uevent(const struct device *dev, struct kobj_uevent_env *env)
{
	return add_uevent_var(env, "MEMBUF_MAX=%d", MEMBUF_MAX);
}

// Mode of the node devtmpfs creates: let everybody read and write.
static char *membuf_devnode(const struct device *dev, umode_t *mode)
{
	if (mode)
		*mode = 0666;
	return NULL;			/* keep the default name, /dev/membufN */
}

static const struct class membuf_class = {
	.name		= "membuf",
	.dev_groups	= membuf_groups,
	.dev_uevent	= membuf_uevent,
	.devnode	= membuf_devnode,
};
// ANCHOR_END: class

// ANCHOR: init
static int __init membuf_init(void)
{
	unsigned int i;
	int err;

	if (ndevs == 0 || ndevs > 16)
		return -EINVAL;

	// 1. Reserve ndevs device numbers with a dynamically chosen major.
	err = alloc_chrdev_region(&membuf_base, 0, ndevs, "membuf");
	if (err)
		return err;

	// 2. Register the class: creates /sys/class/membuf.
	err = class_register(&membuf_class);
	if (err)
		goto out_region;

	devs = kcalloc(ndevs, sizeof(*devs), GFP_KERNEL);
	if (!devs) {
		err = -ENOMEM;
		goto out_class;
	}

	for (i = 0; i < ndevs; i++) {
		struct membuf_dev *m = &devs[i];
		dev_t devt = MKDEV(MAJOR(membuf_base), MINOR(membuf_base) + i);
		struct device *d;

		mutex_init(&m->lock);
		m->limit = MEMBUF_MAX;
		// 3. Connect the minor to our file_operations: open() works now.
		cdev_init(&m->cdev, &membuf_fops);
		m->cdev.owner = THIS_MODULE;
		err = cdev_add(&m->cdev, devt, 1);
		if (err)
			goto out_devs;
		// 4. Create the struct device: sysfs dir, uevent, /dev node.
		d = device_create(&membuf_class, NULL, devt, m, "membuf%u", i);
		if (IS_ERR(d)) {
			cdev_del(&m->cdev);
			err = PTR_ERR(d);
			goto out_devs;
		}
	}
	pr_info("membuf: %u devices, major %u\n", ndevs, MAJOR(membuf_base));
	return 0;

out_devs:
	while (i--) {
		device_destroy(&membuf_class, devs[i].cdev.dev);
		cdev_del(&devs[i].cdev);
	}
	kfree(devs);
out_class:
	class_unregister(&membuf_class);
out_region:
	unregister_chrdev_region(membuf_base, ndevs);
	return err;
}

static void __exit membuf_exit(void)
{
	unsigned int i;

	// Reverse order: first make the devices disappear, then free memory.
	for (i = 0; i < ndevs; i++) {
		device_destroy(&membuf_class, devs[i].cdev.dev);
		cdev_del(&devs[i].cdev);
	}
	kfree(devs);
	class_unregister(&membuf_class);
	unregister_chrdev_region(membuf_base, ndevs);
	pr_info("membuf: unloaded\n");
}
// ANCHOR_END: init

module_init(membuf_init);
module_exit(membuf_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Chapter 20: in-memory character device with ioctl and sysfs");
