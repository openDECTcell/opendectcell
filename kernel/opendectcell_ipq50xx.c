// SPDX-License-Identifier: GPL-2.0-only
/*
 * openDECTcell - DECT chip control for the AVM FRITZ!Box 4050.
 *
 * IPQ5018 with a DSP Group DCX81 DECT chip. Stage A: chip reset through
 * the /dev/dect0 ioctls the other modules offer, so dect-fwload runs
 * unchanged. The DCX81 has no boot-mode strap. The firmware-load UART is
 * an ordinary tty (ttyMSM1, blsp1_uart2 on GPIO 11/12), which the
 * OpenWrt image enables in its device tree
 * (openwrt/target/qualcommax-fritzbox-4050-dect-uart.patch). The PCM link
 * (the IPQ5018's LPASS block) is not here yet.
 *
 * Facts: docs/models/4050-DECT-analysis.md ([CR 4050/A-0003/0004]).
 */
#include <linux/err.h>
#include <linux/fs.h>
#include <linux/gpio/consumer.h>
#include <linux/gpio/machine.h>
#include <linux/kernel.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/string.h>
#include <linux/uaccess.h>

#include "opendectcell.h"

/*
 * DECT reset: TLMM GPIO 44, low holds the chip in reset [CR 4050/A-0004].
 * Active high in the table; the module drives it low to assert. The TLMM's
 * gpiochip is named after the pinctrl device.
 */
static struct gpiod_lookup_table fritzbox4050_gpio_lookup = {
	.dev_id = "dect0",
	.table = {
		GPIO_LOOKUP("1000000.pinctrl", 44, "reset", GPIO_ACTIVE_HIGH),
		{},
	},
};

struct dect_board {
	const char *compatible;
	const char *transport;
	struct gpiod_lookup_table *gpio_lookup;
};

static const struct dect_board dect_boards[] = {
	{
		.compatible = "avm,fritzbox-4050",
		.transport = "none",	/* LPASS PCM: not yet */
		.gpio_lookup = &fritzbox4050_gpio_lookup,
	},
};

struct opendectcell {
	struct miscdevice misc;
	struct mutex lock;
	const struct dect_board *board;
	struct gpio_desc *reset;
	bool opened;
};

static struct opendectcell dect;

static int dect_open(struct inode *inode, struct file *file)
{
	struct opendectcell *dw = &dect;
	int ret;

	ret = nonseekable_open(inode, file);
	if (ret)
		return ret;

	mutex_lock(&dw->lock);
	if (dw->opened) {
		ret = -EBUSY;
		goto out;
	}
	/*
	 * Claim the line in the state it has: the boot loader and the stock
	 * firmware leave the chip in reset (line low) until a firmware load,
	 * so opening /dev/dect0 alone must not start it.
	 */
	dw->reset = gpiod_get(dw->misc.this_device, "reset", GPIOD_ASIS);
	if (IS_ERR(dw->reset)) {
		ret = PTR_ERR(dw->reset);
		dw->reset = NULL;
		goto out;
	}
	dw->opened = true;
	file->private_data = dw;
	ret = 0;
out:
	mutex_unlock(&dw->lock);
	return ret;
}

/*
 * Leave the line driven as the last ioctl set it: after a good upload the
 * chip must keep running for dect-stubd. gpiod_put() does not change the
 * output.
 */
static void dect_close_locked(struct opendectcell *dw)
{
	if (dw->reset) {
		gpiod_put(dw->reset);
		dw->reset = NULL;
	}
}

static int dect_release(struct inode *inode, struct file *file)
{
	struct opendectcell *dw = file->private_data;

	mutex_lock(&dw->lock);
	dect_close_locked(dw);
	dw->opened = false;
	mutex_unlock(&dw->lock);
	return 0;
}

static long dect_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct opendectcell *dw = file->private_data;
	struct dect_ioc_info info = {};
	__u32 value;
	int ret;

	switch (cmd) {
	case DECT_IOC_INFO:
		info.version = DECT_IOC_VERSION;
		info.stage = DECT_STAGE_A;
		info.features = DECT_FEATURE_RESET;
		strscpy(info.board, dw->board->compatible, sizeof(info.board));
		strscpy(info.transport, dw->board->transport,
			sizeof(info.transport));
		if (copy_to_user((void __user *)arg, &info, sizeof(info)))
			return -EFAULT;
		return 0;
	case DECT_IOC_RESET:
		if (copy_from_user(&value, (void __user *)arg, sizeof(value)))
			return -EFAULT;
		if (value > 1)
			return -EINVAL;
		mutex_lock(&dw->lock);
		/* RESET(1) -> the line low; RESET(0) -> high. */
		ret = dw->reset ? gpiod_direction_output(dw->reset, !value)
				: -ENODEV;
		mutex_unlock(&dw->lock);
		return ret;
	case DECT_IOC_STRAP:
		/* No strap on the DCX81: releasing is a no-op, driving is not. */
		if (copy_from_user(&value, (void __user *)arg, sizeof(value)))
			return -EFAULT;
		return value ? -EOPNOTSUPP : 0;
	case DECT_IOC_PCM_CONFIG:
	case DECT_IOC_PCM_STEP:
	case DECT_IOC_PCM_REGS:
	case DECT_IOC_PCM_STATS:
	case DECT_IOC_PCM_TX_FRAME:
	case DECT_IOC_CAPTURE:
		return -EOPNOTSUPP;
	default:
		return -ENOTTY;
	}
}

static const struct file_operations dect_fops = {
	.owner = THIS_MODULE,
	.open = dect_open,
	.release = dect_release,
	.unlocked_ioctl = dect_ioctl,
};

static int __init dect_init(void)
{
	const struct dect_board *board = NULL;
	struct device_node *root;
	const char *model = "unknown", *compatible = "unknown";
	unsigned int i;
	int ret;

	for (i = 0; i < ARRAY_SIZE(dect_boards); i++) {
		if (of_machine_is_compatible(dect_boards[i].compatible)) {
			board = &dect_boards[i];
			break;
		}
	}
	if (!board) {
		root = of_find_node_by_path("/");
		if (root) {
			of_property_read_string(root, "model", &model);
			of_property_read_string(root, "compatible", &compatible);
			of_node_put(root);
		}
		pr_err("opendectcell: unsupported board: model=%s compatible=%s\n",
		       model, compatible);
		return -ENODEV;
	}

	mutex_init(&dect.lock);
	dect.board = board;
	dect.misc.minor = MISC_DYNAMIC_MINOR;
	dect.misc.name = "dect0";
	dect.misc.mode = 0600;
	dect.misc.fops = &dect_fops;

	gpiod_add_lookup_table(board->gpio_lookup);
	ret = misc_register(&dect.misc);
	if (ret) {
		gpiod_remove_lookup_table(board->gpio_lookup);
		return ret;
	}
	pr_info("openDECTcell: chip control loaded for %s\n", board->compatible);
	return 0;
}

static void __exit dect_exit(void)
{
	misc_deregister(&dect.misc);
	mutex_lock(&dect.lock);
	dect_close_locked(&dect);
	mutex_unlock(&dect.lock);
	gpiod_remove_lookup_table(dect.board->gpio_lookup);
	pr_info("openDECTcell: chip control unloaded\n");
}

module_init(dect_init);
module_exit(dect_exit);

MODULE_LICENSE("GPL v2");
MODULE_AUTHOR("openDECTcell contributors");
MODULE_DESCRIPTION("DECT chip control for the AVM FRITZ!Box 4050");
