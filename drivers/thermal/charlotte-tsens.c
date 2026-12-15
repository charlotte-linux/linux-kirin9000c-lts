// SPDX-License-Identifier: GPL-2.0
/*
 * HiSilicon Kirin 9000C ("charlotte") on-die Tsense thermal driver.
 *
 * Reads per-sensor raw ADC codes via FF-A SP 0x8004 (FID 0xc5009900) and
 * converts them using the platform calibration constants from W515x DT:
 *   adc_start = 0x1a8 (424), adc_end = 0x2cf (719), delta = 5,
 *   range = [-40 C, +125 C].
 */

#include <linux/device.h>
#include <linux/err.h>
#include <linux/firmware/charlotte-ffa.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/slab.h>
#include <linux/thermal.h>

#define TSENS_TEMP_START_C	(-40)
#define TSENS_TEMP_END_C	125
#define TSENS_DEFAULT_ADC_START	0x1a8U
#define TSENS_DEFAULT_ADC_END	0x2cfU
#define TSENS_DEFAULT_ADC_DELTA	5U

struct charlotte_tsens_chan {
	const char *name;
	u32 reg_no;
};

static const struct charlotte_tsens_chan charlotte_tsens_chans[] = {
	{ "cluster0", 0 },
	{ "cluster1", 1 },
	{ "cluster2", 2 },
	{ "gpu",      3 },
	{ "modem",    4 },
	{ "npu",      5 },
	{ "peri",     6 },
};

struct charlotte_tsens;

struct charlotte_tsens_sensor {
	struct charlotte_tsens *parent;
	struct thermal_zone_device *tz;
	const char *name;
	u32 reg_no;
};

struct charlotte_tsens {
	struct device *dev;
	u32 adc_start;
	u32 adc_end;
	u32 adc_delta;
	struct charlotte_tsens_sensor sensors[ARRAY_SIZE(charlotte_tsens_chans)];
};

static int charlotte_tsens_get_temp(struct thermal_zone_device *tz, int *temp)
{
	struct charlotte_tsens_sensor *s = thermal_zone_device_priv(tz);
	struct charlotte_tsens *ts = s->parent;
	struct charlotte_ffa_data resp = { };
	int adc, degc, ret;

	ret = charlotte_ffa_call(CHARLOTTE_FID_TSENS_READ, s->reg_no, 0, 0, 0, &resp);
	if (ret)
		return ret;

	adc = (int)resp.data1;
	if (adc < (int)ts->adc_start || adc > (int)ts->adc_end ||
	    ts->adc_end <= ts->adc_start)
		return -ERANGE;

	degc = ((adc - (int)ts->adc_start) *
		(TSENS_TEMP_END_C - TSENS_TEMP_START_C)) /
		(int)(ts->adc_end - ts->adc_start) -
		(int)ts->adc_delta + TSENS_TEMP_START_C;

	*temp = degc * 1000;
	return 0;
}

static const struct thermal_zone_device_ops charlotte_tsens_ops = {
	.get_temp = charlotte_tsens_get_temp,
};

static int charlotte_tsens_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct charlotte_tsens *ts;
	int i, registered = 0;

	ts = devm_kzalloc(dev, sizeof(*ts), GFP_KERNEL);
	if (!ts)
		return -ENOMEM;

	ts->dev = dev;
	ts->adc_start = TSENS_DEFAULT_ADC_START;
	ts->adc_end = TSENS_DEFAULT_ADC_END;
	ts->adc_delta = TSENS_DEFAULT_ADC_DELTA;
	of_property_read_u32(dev->of_node, "hisilicon,adc-start", &ts->adc_start);
	of_property_read_u32(dev->of_node, "hisilicon,adc-end", &ts->adc_end);
	of_property_read_u32(dev->of_node, "hisilicon,adc-delta", &ts->adc_delta);

	for (i = 0; i < ARRAY_SIZE(charlotte_tsens_chans); i++) {
		struct charlotte_tsens_sensor *s = &ts->sensors[i];
		int temp = 0;

		s->parent = ts;
		s->name = charlotte_tsens_chans[i].name;
		s->reg_no = charlotte_tsens_chans[i].reg_no;

		s->tz = thermal_zone_device_register_with_trips(s->name, NULL, 0,
								s, &charlotte_tsens_ops,
								NULL, 0, 0);
		if (IS_ERR(s->tz)) {
			dev_warn(dev, "failed to register thermal zone %s: %ld\n",
				 s->name, PTR_ERR(s->tz));
			s->tz = NULL;
			continue;
		}
		thermal_zone_device_enable(s->tz);
		registered++;

		if (!charlotte_tsens_get_temp(s->tz, &temp))
			dev_info(dev, "sensor %-8s = %d.%d C\n",
				 s->name, temp / 1000, abs(temp % 1000) / 100);
	}

	platform_set_drvdata(pdev, ts);
	dev_info(dev, "registered %d on-die thermal zones via FF-A\n", registered);
	return 0;
}

static void charlotte_tsens_remove(struct platform_device *pdev)
{
	struct charlotte_tsens *ts = platform_get_drvdata(pdev);
	int i;

	for (i = 0; i < ARRAY_SIZE(charlotte_tsens_chans); i++) {
		if (ts->sensors[i].tz)
			thermal_zone_device_unregister(ts->sensors[i].tz);
	}
}

static const struct of_device_id charlotte_tsens_of_match[] = {
	{ .compatible = "hisilicon,charlotte-tsens" },
	{ }
};
MODULE_DEVICE_TABLE(of, charlotte_tsens_of_match);

static struct platform_driver charlotte_tsens_driver = {
	.probe = charlotte_tsens_probe,
	.remove = charlotte_tsens_remove,
	.driver = {
		.name = "charlotte-tsens",
		.of_match_table = charlotte_tsens_of_match,
	},
};
module_platform_driver(charlotte_tsens_driver);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("HiSilicon Kirin 9000C on-die FF-A thermal sensor driver");
