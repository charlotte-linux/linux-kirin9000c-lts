// SPDX-License-Identifier: GPL-2.0
/*
 * HiSilicon Kirin 9000C ("charlotte") IP power-domain regulator driver.
 *
 * Drives the SoC IP power domains (media1_subsys, media2_subsys, vivobus,
 * dsssubsys, asp, g3d, etc.) through FF-A SP 0x8004 (FID 0xc3000700).
 *
 * Domains that UEFI leaves live (such as media1_subsys/vivobus/dsssubsys
 * feeding the active GOP framebuffer) are marked regulator-boot-on and
 * regulator-always-on in DT; their initial software state is set enabled
 * so the regulator core neither tears down nor re-resets the live display.
 */

#include <linux/delay.h>
#include <linux/device.h>
#include <linux/err.h>
#include <linux/firmware/charlotte-ffa.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/pm.h>
#include <linux/regulator/driver.h>
#include <linux/regulator/machine.h>
#include <linux/regulator/of_regulator.h>
#include <linux/slab.h>
#include <linux/sysfs.h>

struct charlotte_ip_reg {
	struct device *dev;
	struct regulator_desc rdesc;
	struct mutex lock;
	u32 reg_id;
	bool boot_on;
	bool enabled;
};

static int charlotte_ip_reg_set(struct charlotte_ip_reg *sreg, bool enable)
{
	struct charlotte_ffa_data resp = { };
	int ret;

	mutex_lock(&sreg->lock);
	if (sreg->enabled == enable) {
		mutex_unlock(&sreg->lock);
		return 0;
	}

	ret = charlotte_ffa_call(CHARLOTTE_FID_IP_REGULATOR,
				 sreg->reg_id, enable ? 1 : 0, 0, 0, &resp);
	if (ret) {
		dev_err(sreg->dev, "FF-A transport error for %s (id=%#x, en=%d): %d\n",
			sreg->rdesc.name, sreg->reg_id, enable, ret);
		mutex_unlock(&sreg->lock);
		return ret;
	}

	if ((int)resp.data0 != 0) {
		dev_err(sreg->dev, "SP rejected %s (id=%#x, en=%d): %ld\n",
			sreg->rdesc.name, sreg->reg_id, enable,
			(long)resp.data0);
		mutex_unlock(&sreg->lock);
		return -EIO;
	}

	sreg->enabled = enable;
	dev_dbg(sreg->dev, "%s (id=%#x) %s\n",
		sreg->rdesc.name, sreg->reg_id, enable ? "enabled" : "disabled");
	mutex_unlock(&sreg->lock);
	return 0;
}

static int charlotte_ip_reg_enable(struct regulator_dev *rdev)
{
	return charlotte_ip_reg_set(rdev_get_drvdata(rdev), true);
}

static int charlotte_ip_reg_disable(struct regulator_dev *rdev)
{
	return charlotte_ip_reg_set(rdev_get_drvdata(rdev), false);
}

static int charlotte_ip_reg_is_enabled(struct regulator_dev *rdev)
{
	struct charlotte_ip_reg *sreg = rdev_get_drvdata(rdev);

	return sreg->enabled ? 1 : 0;
}

static const struct regulator_ops charlotte_ip_reg_ops = {
	.enable = charlotte_ip_reg_enable,
	.disable = charlotte_ip_reg_disable,
	.is_enabled = charlotte_ip_reg_is_enabled,
};

static struct charlotte_ip_reg *g_charlotte_ip_regs[32];

static int charlotte_ip_reg_register_child(struct device *dev,
					   struct device_node *child)
{
	struct charlotte_ip_reg *sreg;
	struct regulator_config cfg = { };
	struct regulator_dev *rdev;
	const char *name;
	u32 reg_id;
	int ret;

	ret = of_property_read_u32(child, "hisilicon,regulator-id", &reg_id);
	if (ret) {
		dev_err(dev, "%pOFn: missing hisilicon,regulator-id\n", child);
		return ret;
	}

	if (of_property_read_string(child, "regulator-name", &name))
		name = child->name;

	sreg = devm_kzalloc(dev, sizeof(*sreg), GFP_KERNEL);
	if (!sreg)
		return -ENOMEM;

	sreg->dev = dev;
	sreg->reg_id = reg_id;
	mutex_init(&sreg->lock);

	/*
	 * Preserve boot-on domains (media1/vivobus/dsssubsys) without
	 * re-issuing a power-on reset across UEFI's live GOP scanout.
	 */
	if (of_property_read_bool(child, "regulator-boot-on")) {
		sreg->boot_on = true;
		sreg->enabled = true;
	}

	sreg->rdesc.name = devm_kstrdup(dev, name, GFP_KERNEL);
	if (!sreg->rdesc.name)
		return -ENOMEM;
	sreg->rdesc.id = reg_id;
	sreg->rdesc.type = REGULATOR_VOLTAGE;
	sreg->rdesc.ops = &charlotte_ip_reg_ops;
	sreg->rdesc.owner = THIS_MODULE;
	if (of_property_present(child, "vin-supply"))
		sreg->rdesc.supply_name = "vin";

	cfg.dev = dev;
	cfg.of_node = child;
	cfg.driver_data = sreg;
	cfg.init_data = of_get_regulator_init_data(dev, child, &sreg->rdesc);
	if (!cfg.init_data)
		return -ENOMEM;

	rdev = devm_regulator_register(dev, &sreg->rdesc, &cfg);
	if (IS_ERR(rdev)) {
		ret = PTR_ERR(rdev);
		if (ret != -EPROBE_DEFER)
			dev_err(dev, "failed to register %s (id=%#x): %d\n",
				sreg->rdesc.name, reg_id, ret);
		return ret;
	}

	if (reg_id < ARRAY_SIZE(g_charlotte_ip_regs))
		g_charlotte_ip_regs[reg_id] = sreg;

	dev_info(dev, "registered IP regulator %s (id=%#x, boot_on=%d)\n",
		 sreg->rdesc.name, reg_id, sreg->enabled);
	return 0;
}

static int charlotte_ip_reg_test_domain(u32 reg_id, int *on_ret, int *off_ret)
{
	struct charlotte_ffa_data resp = { };
	int r1, r2;

	r1 = charlotte_ffa_call(CHARLOTTE_FID_IP_REGULATOR, reg_id, 1, 0, 0, &resp);
	*on_ret = r1 ? r1 : (int)resp.data0;
	usleep_range(1000, 1500);
	memset(&resp, 0, sizeof(resp));
	r2 = charlotte_ffa_call(CHARLOTTE_FID_IP_REGULATOR, reg_id, 0, 0, 0, &resp);
	*off_ret = r2 ? r2 : (int)resp.data0;
	return (*on_ret || *off_ret) ? -EIO : 0;
}

static ssize_t self_test_show(struct device *dev,
			      struct device_attribute *attr, char *buf)
{
	int g3d_on = 0, g3d_off = 0, asp_on = 0, asp_off = 0;
	bool g3d_busy = g_charlotte_ip_regs[0x0d] && g_charlotte_ip_regs[0x0d]->enabled;
	bool asp_busy = g_charlotte_ip_regs[0x0c] && g_charlotte_ip_regs[0x0c]->enabled;
	ssize_t len = 0;

	if (g3d_busy) {
		len += sysfs_emit_at(buf, len, "g3d(0x0d): busy (skipped)\n");
	} else {
		charlotte_ip_reg_test_domain(0x0d, &g3d_on, &g3d_off);
		len += sysfs_emit_at(buf, len, "g3d(0x0d): on=%d off=%d\n",
				     g3d_on, g3d_off);
	}

	if (asp_busy) {
		len += sysfs_emit_at(buf, len, "asp(0x0c): busy (skipped)\n");
	} else {
		charlotte_ip_reg_test_domain(0x0c, &asp_on, &asp_off);
		len += sysfs_emit_at(buf, len, "asp(0x0c): on=%d off=%d\n",
				     asp_on, asp_off);
	}

	return len;
}
static DEVICE_ATTR_RO(self_test);

static struct attribute *charlotte_ip_reg_attrs[] = {
	&dev_attr_self_test.attr,
	NULL,
};
ATTRIBUTE_GROUPS(charlotte_ip_reg);

static int charlotte_ip_reg_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *child;
	int ret, count = 0;

	for_each_available_child_of_node(dev->of_node, child) {
		ret = charlotte_ip_reg_register_child(dev, child);
		if (ret) {
			of_node_put(child);
			return ret;
		}
		count++;
	}

	dev_info(dev, "registered %d IP regulators via FF-A\n", count);
	return 0;
}

static int charlotte_ip_reg_restore(struct device *dev)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(g_charlotte_ip_regs); i++) {
		struct charlotte_ip_reg *sreg = g_charlotte_ip_regs[i];
		struct charlotte_ffa_data resp = { };
		int ret;

		if (!sreg)
			continue;

		mutex_lock(&sreg->lock);
		if (sreg->enabled && !sreg->boot_on) {
			ret = charlotte_ffa_call(CHARLOTTE_FID_IP_REGULATOR,
						 sreg->reg_id, 1, 0, 0, &resp);
			if (ret)
				dev_err(dev, "S4 restore failed for %s (id=%#x): %d\n",
					sreg->rdesc.name, sreg->reg_id, ret);
			else
				dev_info(dev, "S4 restored IP regulator %s (id=%#x)\n",
					 sreg->rdesc.name, sreg->reg_id);
		}
		mutex_unlock(&sreg->lock);
	}
	return 0;
}

static const struct dev_pm_ops charlotte_ip_reg_pm_ops = {
	.restore = pm_sleep_ptr(charlotte_ip_reg_restore),
};

static const struct of_device_id charlotte_ip_reg_of_match[] = {
	{ .compatible = "hisilicon,charlotte-ip-regulator" },
	{ }
};
MODULE_DEVICE_TABLE(of, charlotte_ip_reg_of_match);

static struct platform_driver charlotte_ip_reg_driver = {
	.probe = charlotte_ip_reg_probe,
	.driver = {
		.name = "charlotte-ip-regulator",
		.of_match_table = charlotte_ip_reg_of_match,
		.dev_groups = charlotte_ip_reg_groups,
		.pm = pm_sleep_ptr(&charlotte_ip_reg_pm_ops),
	},
};

static int __init charlotte_ip_reg_init(void)
{
	return platform_driver_register(&charlotte_ip_reg_driver);
}
subsys_initcall(charlotte_ip_reg_init);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("HiSilicon Kirin 9000C FF-A IP regulator driver");
