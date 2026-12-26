// SPDX-License-Identifier: GPL-2.0
// kobjdemo: a bare kobject in /sys/kernel/kobjdemo with two attributes.
// No struct device, no bus, no class: just the object model under sysfs.
#include <linux/kobject.h>
#include <linux/module.h>
#include <linux/sysfs.h>

static struct kobject *kobj;
static int value;
static atomic_t reads = ATOMIC_INIT(0);

// ANCHOR: attrs
static ssize_t value_show(struct kobject *kobj, struct kobj_attribute *attr, char *buf)
{
	atomic_inc(&reads);
	return sysfs_emit(buf, "%d\n", value);
}

static ssize_t value_store(struct kobject *kobj, struct kobj_attribute *attr,
			   const char *buf, size_t count)
{
	int err = kstrtoint(buf, 0, &value);

	return err ? err : count;
}
static struct kobj_attribute value_attr = __ATTR_RW(value);

static ssize_t reads_show(struct kobject *kobj, struct kobj_attribute *attr, char *buf)
{
	return sysfs_emit(buf, "%d\n", atomic_read(&reads));
}
static struct kobj_attribute reads_attr = __ATTR_RO(reads);

static struct attribute *kobjdemo_attrs[] = {
	&value_attr.attr,
	&reads_attr.attr,
	NULL,
};
static const struct attribute_group kobjdemo_group = {
	.attrs = kobjdemo_attrs,
};
// ANCHOR_END: attrs

// ANCHOR: init
static int __init kobjdemo_init(void)
{
	int err;

	// kernel_kobj is /sys/kernel; the new kobject gets a dynamic ktype
	// whose release() frees it when the last reference is dropped.
	kobj = kobject_create_and_add("kobjdemo", kernel_kobj);
	if (!kobj)
		return -ENOMEM;
	err = sysfs_create_group(kobj, &kobjdemo_group);
	if (err)
		kobject_put(kobj);
	return err;
}

static void __exit kobjdemo_exit(void)
{
	kobject_put(kobj);	/* removes the directory and frees the object */
}
// ANCHOR_END: init

module_init(kobjdemo_init);
module_exit(kobjdemo_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Chapter 20: kobject with sysfs attributes");
