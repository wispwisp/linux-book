// SPDX-License-Identifier: GPL-2.0
// platdrv: a platform driver for the "platdemo" devices made by platdev.
// The bus matches devices and the driver by name and calls probe() for
// every pair; remove() is called on unbind, device removal or rmmod.
#include <linux/device.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/slab.h>

// Must match platdev.c; a real board passes it through a shared header
// in include/linux/platform_data/.
struct platdemo_pdata {
	const char *label;
};

// ANCHOR: priv
// Per-device state of the driver, allocated in probe().
struct platdemo {
	struct resource *irq;
	const char *label;
	atomic_t pokes;			/* stores may run concurrently */
};

static ssize_t pokes_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct platdemo *pd = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%d\n", atomic_read(&pd->pokes));
}

static ssize_t pokes_store(struct device *dev, struct device_attribute *attr,
			   const char *buf, size_t count)
{
	struct platdemo *pd = dev_get_drvdata(dev);

	dev_info(dev, "poked (%s), %d times\n", pd->label,
		 atomic_inc_return(&pd->pokes));
	return count;
}
static DEVICE_ATTR_RW(pokes);

static struct attribute *platdemo_attrs[] = {
	&dev_attr_pokes.attr,
	NULL,
};
ATTRIBUTE_GROUPS(platdemo);
// ANCHOR_END: priv

// ANCHOR: probe
static int platdemo_probe(struct platform_device *pdev)
{
	const struct platdemo_pdata *pdata = dev_get_platdata(&pdev->dev);
	struct platdemo *pd;

	if (!pdata)
		return -EINVAL;
	// devm_*: freed automatically when the driver is unbound.
	pd = devm_kzalloc(&pdev->dev, sizeof(*pd), GFP_KERNEL);
	if (!pd)
		return -ENOMEM;
	pd->irq = platform_get_resource(pdev, IORESOURCE_IRQ, 0);
	if (!pd->irq)
		return -ENODEV;
	pd->label = pdata->label;
	platform_set_drvdata(pdev, pd);
	dev_info(&pdev->dev, "probe: %s, %pR\n", pd->label, pd->irq);
	return 0;
}

static void platdemo_remove(struct platform_device *pdev)
{
	struct platdemo *pd = platform_get_drvdata(pdev);

	dev_info(&pdev->dev, "remove: %s after %d pokes\n", pd->label,
		 atomic_read(&pd->pokes));
}

static struct platform_driver platdemo_driver = {
	.probe	= platdemo_probe,
	.remove	= platdemo_remove,
	.driver	= {
		.name		= "platdemo",	/* matched against device names */
		.dev_groups	= platdemo_groups,	/* added after probe */
	},
};
module_platform_driver(platdemo_driver);
// ANCHOR_END: probe

MODULE_ALIAS("platform:platdemo");
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Chapter 20: platform driver bound by name");
