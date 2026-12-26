// SPDX-License-Identifier: GPL-2.0
// platdev: registers two devices on the platform bus, as board code or
// firmware tables do for devices that cannot be discovered. Each device
// carries a resource (a fake IRQ number) and platform data for the driver.
#include <linux/ioport.h>
#include <linux/module.h>
#include <linux/platform_device.h>

// ANCHOR: devs
struct platdemo_pdata {
	const char *label;		/* what the board says about this unit */
};

static const struct platdemo_pdata pdata[] = {
	{ .label = "left sensor" },
	{ .label = "right sensor" },
};

static struct platform_device *pdevs[ARRAY_SIZE(pdata)];

static int __init platdev_init(void)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(pdata); i++) {
		// A pretend interrupt line; the driver never requests it.
		struct resource res = DEFINE_RES_IRQ(100 + i);

		// Name "platdemo" + id i gives the device name "platdemo.i".
		pdevs[i] = platform_device_register_resndata(NULL, "platdemo", i,
							     &res, 1, &pdata[i],
							     sizeof(pdata[i]));
		if (IS_ERR(pdevs[i])) {
			int err = PTR_ERR(pdevs[i]);

			while (i--)
				platform_device_unregister(pdevs[i]);
			return err;
		}
	}
	return 0;
}
// ANCHOR_END: devs

static void __exit platdev_exit(void)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(pdevs); i++)
		platform_device_unregister(pdevs[i]);
}

module_init(platdev_init);
module_exit(platdev_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Chapter 20: platform devices for the platdemo driver");
