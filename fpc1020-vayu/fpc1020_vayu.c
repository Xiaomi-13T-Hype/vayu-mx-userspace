// SPDX-License-Identifier: GPL-2.0-only
/*
 * Open-source fpc1020_tee sysfs + real TLMM GPIO 37/120 driver for SM8150 vayu.
 */
#include <linux/atomic.h>
#include <linux/delay.h>
#include <linux/device.h>
#include <linux/gpio/consumer.h>
#include <linux/gpio/driver.h>
#include <linux/gpio/machine.h>
#include <linux/interrupt.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/sysfs.h>

#define VAYU_TLMM_CHIP_LABEL "3100000.pinctrl"
#define VAYU_RST_OFFSET      37
#define VAYU_IRQ_OFFSET      120

struct fpc_vayu_data {
	struct device *dev;
	struct gpio_desc *rst_gpiod;
	struct gpio_desc *irq_gpiod;
	atomic_t wakeup_enabled;
	bool irq_enabled;
	bool prepared;
};

static struct platform_device *fpc_pdev;
static struct gpiod_lookup_table fpc_gpio_table = {
	.dev_id = "fpc1020",
	.table = {
		GPIO_LOOKUP(VAYU_TLMM_CHIP_LABEL, VAYU_RST_OFFSET, "rst", GPIO_ACTIVE_HIGH),
		GPIO_LOOKUP(VAYU_TLMM_CHIP_LABEL, VAYU_IRQ_OFFSET, "irq", GPIO_ACTIVE_HIGH),
		{ }
	},
};

static void do_hw_reset(struct fpc_vayu_data *d)
{
	if (!d->rst_gpiod)
		return;
	gpiod_set_value_cansleep(d->rst_gpiod, 1);
	usleep_range(3000, 3500);
	gpiod_set_value_cansleep(d->rst_gpiod, 0);
	usleep_range(10000, 11000);
	gpiod_set_value_cansleep(d->rst_gpiod, 1);
	usleep_range(1250, 1500);
	pr_info("fpc1020_vayu: real hw_reset done (irq=%d)\n",
		d->irq_gpiod ? gpiod_get_value_cansleep(d->irq_gpiod) : -1);
}

static ssize_t clk_enable_store(struct device *dev, struct device_attribute *attr,
				const char *buf, size_t count) { return count; }
static DEVICE_ATTR_WO(clk_enable);

static ssize_t pinctl_set_store(struct device *dev, struct device_attribute *attr,
				const char *buf, size_t count) { return count; }
static DEVICE_ATTR_WO(pinctl_set);

static ssize_t regulator_enable_store(struct device *dev, struct device_attribute *attr,
				      const char *buf, size_t count) { return count; }
static DEVICE_ATTR_WO(regulator_enable);

static ssize_t hw_reset_store(struct device *dev, struct device_attribute *attr,
			      const char *buf, size_t count)
{
	struct fpc_vayu_data *d = dev_get_drvdata(dev);
	pr_info("fpc1020_vayu: hw_reset '%.*s'\n", (int)strcspn(buf, "\r\n"), buf);
	do_hw_reset(d);
	return count;
}
static DEVICE_ATTR_WO(hw_reset);

static ssize_t device_prepare_store(struct device *dev, struct device_attribute *attr,
				    const char *buf, size_t count)
{
	struct fpc_vayu_data *d = dev_get_drvdata(dev);
	pr_info("fpc1020_vayu: device_prepare '%.*s'\n", (int)strcspn(buf, "\r\n"), buf);
	if (strncmp(buf, "enable", 6) == 0) {
		d->prepared = true;
		do_hw_reset(d);
	} else {
		d->prepared = false;
	}
	return count;
}
static DEVICE_ATTR_WO(device_prepare);

static ssize_t wakeup_enable_store(struct device *dev, struct device_attribute *attr,
				   const char *buf, size_t count)
{
	struct fpc_vayu_data *d = dev_get_drvdata(dev);
	atomic_set(&d->wakeup_enabled, (count > 0 && buf[0] == 'e') ? 1 : 0);
	return count;
}
static DEVICE_ATTR_WO(wakeup_enable);

static ssize_t irq_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct fpc_vayu_data *d = dev_get_drvdata(dev);
	int v = d->irq_gpiod ? gpiod_get_value_cansleep(d->irq_gpiod) : 0;
	return scnprintf(buf, PAGE_SIZE, "%d\n", v);
}
static ssize_t irq_store(struct device *dev, struct device_attribute *attr,
			 const char *buf, size_t count) { return count; }
static DEVICE_ATTR_RW(irq);

static ssize_t irq_enable_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct fpc_vayu_data *d = dev_get_drvdata(dev);
	return scnprintf(buf, PAGE_SIZE, "%d\n", d->irq_enabled ? 1 : 0);
}
static ssize_t irq_enable_store(struct device *dev, struct device_attribute *attr,
				const char *buf, size_t count)
{
	struct fpc_vayu_data *d = dev_get_drvdata(dev);
	d->irq_enabled = (count > 0 && buf[0] == '1');
	return count;
}
static DEVICE_ATTR_RW(irq_enable);

static ssize_t fingerdown_wait_store(struct device *dev, struct device_attribute *attr,
				     const char *buf, size_t count) { return count; }
static DEVICE_ATTR_WO(fingerdown_wait);

static ssize_t vendor_store(struct device *dev, struct device_attribute *attr,
			    const char *buf, size_t count) { return count; }
static DEVICE_ATTR_WO(vendor);

static ssize_t screen_status_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return scnprintf(buf, PAGE_SIZE, "1\n");
}
static DEVICE_ATTR_RO(screen_status);

static ssize_t modalias_show(struct device *dev,
			     struct device_attribute *attr, char *buf)
{
	return scnprintf(buf, PAGE_SIZE, "of:Nfingerprint_fpcT<NULL>Cfpc,fpc1020\n");
}
static DEVICE_ATTR_RO(modalias);

static struct attribute *fpc_attrs[] = {
	&dev_attr_clk_enable.attr,
	&dev_attr_pinctl_set.attr,
	&dev_attr_regulator_enable.attr,
	&dev_attr_hw_reset.attr,
	&dev_attr_device_prepare.attr,
	&dev_attr_wakeup_enable.attr,
	&dev_attr_irq.attr,
	&dev_attr_irq_enable.attr,
	&dev_attr_fingerdown_wait.attr,
	&dev_attr_vendor.attr,
	&dev_attr_screen_status.attr,
	NULL,
};

static const struct attribute_group fpc_attr_group = {
	.attrs = fpc_attrs,
};

static int fpc_probe(struct platform_device *pdev)
{
	struct fpc_vayu_data *d;
	int rc;

	d = devm_kzalloc(&pdev->dev, sizeof(*d), GFP_KERNEL);
	if (!d)
		return -ENOMEM;

	d->dev = &pdev->dev;
	d->rst_gpiod = devm_gpiod_get_optional(&pdev->dev, "rst", GPIOD_OUT_HIGH);
	if (IS_ERR(d->rst_gpiod)) {
		dev_warn(&pdev->dev, "rst gpiod error: %ld\n", PTR_ERR(d->rst_gpiod));
		d->rst_gpiod = NULL;
	}
	d->irq_gpiod = devm_gpiod_get_optional(&pdev->dev, "irq", GPIOD_IN);
	if (IS_ERR(d->irq_gpiod)) {
		dev_warn(&pdev->dev, "irq gpiod error: %ld\n", PTR_ERR(d->irq_gpiod));
		d->irq_gpiod = NULL;
	}

	platform_set_drvdata(pdev, d);
	rc = sysfs_create_group(&pdev->dev.kobj, &fpc_attr_group);
	if (rc)
		return rc;

	dev_info(&pdev->dev, "fpc1020_vayu ready (rst=%d irq=%d)\n",
		 !!d->rst_gpiod, !!d->irq_gpiod);
	return 0;
}

static void fpc_remove(struct platform_device *pdev)
{
	sysfs_remove_group(&pdev->dev.kobj, &fpc_attr_group);
}

static struct platform_driver fpc_driver = {
	.driver = {
		.name = "fpc1020",
	},
	.probe = fpc_probe,
	.remove = fpc_remove,
};

static int __init fpc_init(void)
{
	int rc;

	gpiod_add_lookup_table(&fpc_gpio_table);
	rc = platform_driver_register(&fpc_driver);
	if (rc) {
		gpiod_remove_lookup_table(&fpc_gpio_table);
		return rc;
	}

	fpc_pdev = platform_device_register_simple("fpc1020", -1, NULL, 0);
	if (IS_ERR(fpc_pdev)) {
		rc = PTR_ERR(fpc_pdev);
		platform_driver_unregister(&fpc_driver);
		gpiod_remove_lookup_table(&fpc_gpio_table);
		return rc;
	}
	return 0;
}

static void __exit fpc_exit(void)
{
	platform_device_unregister(fpc_pdev);
	platform_driver_unregister(&fpc_driver);
	gpiod_remove_lookup_table(&fpc_gpio_table);
}

module_init(fpc_init);
module_exit(fpc_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("fpc1020_tee sysfs + real TLMM GPIO 37/120 shim for SM8150 vayu");
