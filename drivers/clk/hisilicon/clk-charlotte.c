// SPDX-License-Identifier: GPL-2.0
/*
 * HiSilicon Kirin 9000C ("charlotte") peripheral CRG clock driver +
 * FF-A clock service helper.
 *
 * Implements the write-1-to-enable (PEREN), write-1-to-disable (PERDIS = +4),
 * and read-status (PERCLKEN = +8) peripheral gates in CRGPERI (0xffb85000)
 * needed by I2C2/3/4/6/7 and WDT0, plus a clean FF-A wrapper for FID
 * 0xc3003b00 (media/DPU/GPU PLLs).
 */

#include <linux/clk-provider.h>
#include <linux/device.h>
#include <linux/err.h>
#include <linux/firmware/charlotte-ffa.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/slab.h>
#include <linux/spinlock.h>

/* Clock IDs exposed via #clock-cells = <1> */
#define CLK_CHARLOTTE_I2C2		0
#define CLK_CHARLOTTE_I2C3		1
#define CLK_CHARLOTTE_I2C4		2
#define CLK_CHARLOTTE_I2C6		3
#define CLK_CHARLOTTE_I2C7		4
#define CLK_CHARLOTTE_WDT0		5
#define CLK_CHARLOTTE_APB_PCLK		6
#define CLK_CHARLOTTE_NR_CLKS		7

#define CHARLOTTE_I2C_MUX_RATE_HZ	112000000UL	/* 0x6acfc00 */

struct charlotte_crg_gate {
	struct clk_hw hw;
	void __iomem *base;
	u32 en_off;
	u8 bit_idx;
	spinlock_t *lock;
};

#define to_charlotte_gate(_hw) container_of(_hw, struct charlotte_crg_gate, hw)

static int charlotte_gate_enable(struct clk_hw *hw)
{
	struct charlotte_crg_gate *g = to_charlotte_gate(hw);
	unsigned long flags;

	spin_lock_irqsave(g->lock, flags);
	writel(BIT(g->bit_idx), g->base + g->en_off);
	readl(g->base + g->en_off + 0x8); /* flush posted write */
	spin_unlock_irqrestore(g->lock, flags);
	return 0;
}

static void charlotte_gate_disable(struct clk_hw *hw)
{
	struct charlotte_crg_gate *g = to_charlotte_gate(hw);
	unsigned long flags;

	spin_lock_irqsave(g->lock, flags);
	writel(BIT(g->bit_idx), g->base + g->en_off + 0x4);
	spin_unlock_irqrestore(g->lock, flags);
}

static int charlotte_gate_is_enabled(struct clk_hw *hw)
{
	struct charlotte_crg_gate *g = to_charlotte_gate(hw);

	return !!(readl(g->base + g->en_off + 0x8) & BIT(g->bit_idx));
}

static const struct clk_ops charlotte_crg_gate_ops = {
	.enable = charlotte_gate_enable,
	.disable = charlotte_gate_disable,
	.is_enabled = charlotte_gate_is_enabled,
};

struct charlotte_gate_desc {
	unsigned int id;
	const char *name;
	const char *parent;
	u32 en_off;
	u8 bit_idx;
	unsigned long flags;
};

/* Verified from vendor clk-char-cs.c against CRGPERI 0xffb85000 */
static const struct charlotte_gate_desc charlotte_crg_gates[] = {
	{ CLK_CHARLOTTE_I2C2, "clk_i2c2", "clkmux_i2c", 0x20, 1,  0 },
	{ CLK_CHARLOTTE_I2C3, "clk_i2c3", "clkmux_i2c", 0x20, 7,  0 },
	{ CLK_CHARLOTTE_I2C4, "clk_i2c4", "clkmux_i2c", 0x20, 27, 0 },
	{ CLK_CHARLOTTE_I2C6, "clk_i2c6", "clkmux_i2c", 0x10, 30, 0 },
	{ CLK_CHARLOTTE_I2C7, "clk_i2c7", "clkmux_i2c", 0x10, 31, 0 },
	{ CLK_CHARLOTTE_WDT0, "pclk_wd0", "apb_pclk",   0x20, 16, CLK_IGNORE_UNUSED },
};

int charlotte_clk_ffa_call(u64 a1, u64 a2, u64 a3, u64 a4)
{
	struct charlotte_ffa_data resp = { };
	int ret;

	ret = charlotte_ffa_call(CHARLOTTE_FID_CLK, a1, a2, a3, a4, &resp);
	if (ret)
		return ret;
	return (int)resp.data0;
}
EXPORT_SYMBOL_GPL(charlotte_clk_ffa_call);

static DEFINE_SPINLOCK(charlotte_crg_lock);

static int charlotte_crg_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct clk_hw_onecell_data *data;
	struct clk_hw *i2c_mux, *apb_clk;
	struct resource *res;
	void __iomem *base;
	int i, ret;

	/* Map CRGPERI non-exclusively so peripheral reset blocks can share it. */
	res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	if (!res)
		return -ENODEV;
	base = devm_ioremap(dev, res->start, resource_size(res));
	if (!base)
		return -ENOMEM;

	data = devm_kzalloc(dev, struct_size(data, hws, CLK_CHARLOTTE_NR_CLKS),
			    GFP_KERNEL);
	if (!data)
		return -ENOMEM;
	data->num = CLK_CHARLOTTE_NR_CLKS;

	i2c_mux = devm_clk_hw_register_fixed_rate(dev, "clkmux_i2c", NULL, 0,
						  CHARLOTTE_I2C_MUX_RATE_HZ);
	if (IS_ERR(i2c_mux))
		return PTR_ERR(i2c_mux);

	apb_clk = devm_clk_hw_register_fixed_rate(dev, "apb_pclk", NULL, 0,
						  CHARLOTTE_I2C_MUX_RATE_HZ);
	if (IS_ERR(apb_clk))
		return PTR_ERR(apb_clk);
	data->hws[CLK_CHARLOTTE_APB_PCLK] = apb_clk;

	for (i = 0; i < ARRAY_SIZE(charlotte_crg_gates); i++) {
		const struct charlotte_gate_desc *d = &charlotte_crg_gates[i];
		struct clk_init_data init = {
			.name = d->name,
			.ops = &charlotte_crg_gate_ops,
			.parent_names = &d->parent,
			.num_parents = 1,
			.flags = d->flags,
		};
		struct charlotte_crg_gate *g;

		g = devm_kzalloc(dev, sizeof(*g), GFP_KERNEL);
		if (!g)
			return -ENOMEM;
		g->base = base;
		g->en_off = d->en_off;
		g->bit_idx = d->bit_idx;
		g->lock = &charlotte_crg_lock;
		g->hw.init = &init;

		ret = devm_clk_hw_register(dev, &g->hw);
		if (ret) {
			dev_err(dev, "failed to register %s: %d\n", d->name, ret);
			return ret;
		}
		data->hws[d->id] = &g->hw;
	}

	ret = devm_of_clk_add_hw_provider(dev, of_clk_hw_onecell_get, data);
	if (ret)
		return ret;

	dev_info(dev, "registered %u CRGPERI clocks at %pR\n",
		 data->num, res);
	return 0;
}

static const struct of_device_id charlotte_crg_of_match[] = {
	{ .compatible = "hisilicon,charlotte-crg" },
	{ }
};
MODULE_DEVICE_TABLE(of, charlotte_crg_of_match);

static struct platform_driver charlotte_crg_driver = {
	.probe = charlotte_crg_probe,
	.driver = {
		.name = "charlotte-crg",
		.of_match_table = charlotte_crg_of_match,
	},
};

static int __init charlotte_crg_init(void)
{
	return platform_driver_register(&charlotte_crg_driver);
}
core_initcall(charlotte_crg_init);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("HiSilicon Kirin 9000C peripheral CRG clock driver");
