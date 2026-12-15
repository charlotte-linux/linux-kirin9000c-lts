// SPDX-License-Identifier: GPL-2.0
/*
 * HiSilicon HiV500 GPIO controller driver for Kirin 9000C ("charlotte").
 *
 * Each bank exposes up to 32 lines with masked 16-bit data registers
 * (0x04 for lines 0..15, 0x00 for lines 16..31), per-pin control/direction
 * registers at 0x08 + 4*n, raw pin state at 0xdc, and a chained GIC SPI.
 */

#include <linux/bitops.h>
#include <linux/device.h>
#include <linux/errno.h>
#include <linux/gpio/driver.h>
#include <linux/init.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/irq.h>
#include <linux/irqchip/chained_irq.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/spinlock.h>

#define HIV500_GPIO_NR		32
#define HIV500_GPIO_PER_REG	16

#define HIV500_DATA_OFFSET(x)	(((x) > 15) ? 0x000 : 0x004)
#define HIV500_MASK_OFFSET(x)	(((x) > 15) ? (x) : ((x) + 16))
#define HIV500_INTR_CTRL(x)	(0x008 + 0x04 * (x))

#define HIV500_GPIOIM0		0x088
#define HIV500_GPIOIC		0x0a8
#define HIV500_GPIOIS0		0x0b0
#define HIV500_SOURCE_DATA	0x0dc

#define HIV500_HW_SW_SEL	4
#define HIV500_HW_SW_SEL_MASK	20
#define HIV500_DIR_OUT_VAL	(0x00010001U << HIV500_HW_SW_SEL)
#define HIV500_DIR_IN_VAL	BIT(HIV500_HW_SW_SEL_MASK)

#define HIV500_LEVEL_TRIG_EN	0x00010001U
#define HIV500_EDGE_TRIG_EN	0x00010000U
#define HIV500_HIGH_LEVEL_EN	0x00080008U
#define HIV500_LOW_LEVEL_EN	0x00080000U
#define HIV500_RISING_EDGE_EN	0x00060002U
#define HIV500_FALLING_EDGE_EN	0x00060000U
#define HIV500_BOTH_EDGE_EN	0x00060006U

struct hiv500_gpio {
	raw_spinlock_t lock;
	void __iomem *base;
	struct gpio_chip gc;
	int parent_irq;
};

static int hiv500_get_direction(struct gpio_chip *gc, unsigned int offset)
{
	struct hiv500_gpio *chip = gpiochip_get_data(gc);

	if (readl(chip->base + HIV500_INTR_CTRL(offset)) & BIT(HIV500_HW_SW_SEL))
		return GPIO_LINE_DIRECTION_OUT;
	return GPIO_LINE_DIRECTION_IN;
}

static int hiv500_direction_input(struct gpio_chip *gc, unsigned int offset)
{
	struct hiv500_gpio *chip = gpiochip_get_data(gc);
	unsigned long flags;

	raw_spin_lock_irqsave(&chip->lock, flags);
	writel(HIV500_DIR_IN_VAL, chip->base + HIV500_INTR_CTRL(offset));
	raw_spin_unlock_irqrestore(&chip->lock, flags);
	return 0;
}

static int hiv500_direction_output(struct gpio_chip *gc, unsigned int offset,
				   int value)
{
	struct hiv500_gpio *chip = gpiochip_get_data(gc);
	unsigned long flags;
	u32 val;

	val = BIT(HIV500_MASK_OFFSET(offset));
	if (value)
		val |= BIT(offset % HIV500_GPIO_PER_REG);

	raw_spin_lock_irqsave(&chip->lock, flags);
	writel(val, chip->base + HIV500_DATA_OFFSET(offset));
	writel(HIV500_DIR_OUT_VAL, chip->base + HIV500_INTR_CTRL(offset));
	raw_spin_unlock_irqrestore(&chip->lock, flags);
	return 0;
}

static int hiv500_get_value(struct gpio_chip *gc, unsigned int offset)
{
	struct hiv500_gpio *chip = gpiochip_get_data(gc);

	return !!(readl(chip->base + HIV500_SOURCE_DATA) & BIT(offset));
}

static int hiv500_set_value(struct gpio_chip *gc, unsigned int offset,
			    int value)
{
	struct hiv500_gpio *chip = gpiochip_get_data(gc);
	u32 val;

	val = BIT(HIV500_MASK_OFFSET(offset));
	if (value)
		val |= BIT(offset % HIV500_GPIO_PER_REG);
	writel(val, chip->base + HIV500_DATA_OFFSET(offset));
	return 0;
}

static void hiv500_irq_ack(struct irq_data *d)
{
	struct gpio_chip *gc = irq_data_get_irq_chip_data(d);
	struct hiv500_gpio *chip = gpiochip_get_data(gc);
	unsigned long flags;

	raw_spin_lock_irqsave(&chip->lock, flags);
	writel(BIT(irqd_to_hwirq(d)), chip->base + HIV500_GPIOIC);
	raw_spin_unlock_irqrestore(&chip->lock, flags);
}

static void hiv500_irq_mask(struct irq_data *d)
{
	struct gpio_chip *gc = irq_data_get_irq_chip_data(d);
	struct hiv500_gpio *chip = gpiochip_get_data(gc);
	irq_hw_number_t hwirq = irqd_to_hwirq(d);
	unsigned long flags;
	u32 val;

	raw_spin_lock_irqsave(&chip->lock, flags);
	val = readl(chip->base + HIV500_GPIOIM0) | BIT(hwirq);
	writel(val, chip->base + HIV500_GPIOIM0);
	raw_spin_unlock_irqrestore(&chip->lock, flags);
	gpiochip_disable_irq(gc, hwirq);
}

static void hiv500_irq_unmask(struct irq_data *d)
{
	struct gpio_chip *gc = irq_data_get_irq_chip_data(d);
	struct hiv500_gpio *chip = gpiochip_get_data(gc);
	irq_hw_number_t hwirq = irqd_to_hwirq(d);
	unsigned long flags;
	u32 val;

	gpiochip_enable_irq(gc, hwirq);
	raw_spin_lock_irqsave(&chip->lock, flags);
	val = readl(chip->base + HIV500_GPIOIM0) & ~BIT(hwirq);
	writel(val, chip->base + HIV500_GPIOIM0);
	raw_spin_unlock_irqrestore(&chip->lock, flags);
}

static int hiv500_irq_set_type(struct irq_data *d, unsigned int trigger)
{
	struct gpio_chip *gc = irq_data_get_irq_chip_data(d);
	struct hiv500_gpio *chip = gpiochip_get_data(gc);
	irq_hw_number_t offset = irqd_to_hwirq(d);
	unsigned long flags;
	u32 ctrl;

	if (offset >= HIV500_GPIO_NR)
		return -EINVAL;

	if ((trigger & (IRQ_TYPE_LEVEL_HIGH | IRQ_TYPE_LEVEL_LOW)) &&
	    (trigger & (IRQ_TYPE_EDGE_RISING | IRQ_TYPE_EDGE_FALLING)))
		return -EINVAL;

	raw_spin_lock_irqsave(&chip->lock, flags);
	ctrl = 0;
	if (trigger & (IRQ_TYPE_LEVEL_HIGH | IRQ_TYPE_LEVEL_LOW)) {
		ctrl |= HIV500_LEVEL_TRIG_EN;
		ctrl |= (trigger & IRQ_TYPE_LEVEL_HIGH) ?
			HIV500_HIGH_LEVEL_EN : HIV500_LOW_LEVEL_EN;
		irq_set_handler_locked(d, handle_level_irq);
	} else if ((trigger & IRQ_TYPE_EDGE_BOTH) == IRQ_TYPE_EDGE_BOTH) {
		ctrl |= HIV500_EDGE_TRIG_EN | HIV500_BOTH_EDGE_EN;
		irq_set_handler_locked(d, handle_edge_irq);
	} else if (trigger & (IRQ_TYPE_EDGE_RISING | IRQ_TYPE_EDGE_FALLING)) {
		ctrl |= HIV500_EDGE_TRIG_EN;
		ctrl |= (trigger & IRQ_TYPE_EDGE_RISING) ?
			HIV500_RISING_EDGE_EN : HIV500_FALLING_EDGE_EN;
		irq_set_handler_locked(d, handle_edge_irq);
	} else {
		irq_set_handler_locked(d, handle_bad_irq);
		raw_spin_unlock_irqrestore(&chip->lock, flags);
		return 0;
	}

	writel(ctrl, chip->base + HIV500_INTR_CTRL(offset));
	raw_spin_unlock_irqrestore(&chip->lock, flags);
	return 0;
}

static const struct irq_chip hiv500_irq_chip = {
	.name = "hiv500-gpio",
	.irq_ack = hiv500_irq_ack,
	.irq_mask = hiv500_irq_mask,
	.irq_unmask = hiv500_irq_unmask,
	.irq_set_type = hiv500_irq_set_type,
	.flags = IRQCHIP_IMMUTABLE,
	GPIOCHIP_IRQ_RESOURCE_HELPERS,
};

static void hiv500_irq_handler(struct irq_desc *desc)
{
	struct gpio_chip *gc = irq_desc_get_handler_data(desc);
	struct hiv500_gpio *chip = gpiochip_get_data(gc);
	struct irq_chip *irqchip = irq_desc_get_chip(desc);
	unsigned long pending;
	unsigned long offset;

	chained_irq_enter(irqchip, desc);

	pending = readl(chip->base + HIV500_GPIOIS0);
	for_each_set_bit(offset, &pending, gc->ngpio)
		generic_handle_domain_irq(gc->irq.domain, offset);

	chained_irq_exit(irqchip, desc);
}

static int hiv500_gpio_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct hiv500_gpio *chip;
	struct gpio_irq_chip *girq;
	u32 ngpios = HIV500_GPIO_NR;
	int ret;

	chip = devm_kzalloc(dev, sizeof(*chip), GFP_KERNEL);
	if (!chip)
		return -ENOMEM;

	chip->base = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(chip->base))
		return PTR_ERR(chip->base);

	raw_spin_lock_init(&chip->lock);
	of_property_read_u32(dev->of_node, "ngpios", &ngpios);
	if (ngpios == 0 || ngpios > HIV500_GPIO_NR)
		ngpios = HIV500_GPIO_NR;

	chip->gc.label = dev_name(dev);
	chip->gc.parent = dev;
	chip->gc.owner = THIS_MODULE;
	chip->gc.base = -1;
	chip->gc.ngpio = ngpios;
	chip->gc.get_direction = hiv500_get_direction;
	chip->gc.direction_input = hiv500_direction_input;
	chip->gc.direction_output = hiv500_direction_output;
	chip->gc.get = hiv500_get_value;
	chip->gc.set = hiv500_set_value;

	/* Mask and clear any stale interrupts before attaching IRQ domain */
	writel(0xffffffffU, chip->base + HIV500_GPIOIM0);
	writel(0xffffffffU, chip->base + HIV500_GPIOIC);

	chip->parent_irq = platform_get_irq_optional(pdev, 0);
	if (chip->parent_irq > 0) {
		girq = &chip->gc.irq;
		gpio_irq_chip_set_chip(girq, &hiv500_irq_chip);
		girq->parent_handler = hiv500_irq_handler;
		girq->num_parents = 1;
		girq->parents = devm_kcalloc(dev, 1, sizeof(*girq->parents),
					     GFP_KERNEL);
		if (!girq->parents)
			return -ENOMEM;
		girq->parents[0] = chip->parent_irq;
		girq->default_type = IRQ_TYPE_NONE;
		girq->handler = handle_bad_irq;
	}

	ret = devm_gpiochip_add_data(dev, &chip->gc, chip);
	if (ret)
		return ret;

	dev_info(dev, "registered HiV500 GPIO bank (%u lines, irq=%d)\n",
		 chip->gc.ngpio, chip->parent_irq);
	return 0;
}

static const struct of_device_id hiv500_gpio_of_match[] = {
	{ .compatible = "hisilicon,hiv500-gpio" },
	{ }
};
MODULE_DEVICE_TABLE(of, hiv500_gpio_of_match);

static struct platform_driver hiv500_gpio_driver = {
	.probe = hiv500_gpio_probe,
	.driver = {
		.name = "hiv500-gpio",
		.of_match_table = hiv500_gpio_of_match,
	},
};

static int __init hiv500_gpio_init(void)
{
	return platform_driver_register(&hiv500_gpio_driver);
}
subsys_initcall(hiv500_gpio_init);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("HiSilicon HiV500 GPIO controller driver");
