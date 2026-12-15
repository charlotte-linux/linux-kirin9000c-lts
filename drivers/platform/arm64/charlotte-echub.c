// SPDX-License-Identifier: GPL-2.0
/*
 * Huawei PC Embedded Controller ("echub") I2C driver for QingYun W515x-B016.
 *
 * Talks to the board EC at i2c7 address 0x38 using the Huawei echub SMBus/I2C
 * framing with CRC-8 PEC verification, exposing:
 *  - Real-time clock (RTC: CMD_GET_TIME=0x0218, CMD_SET_TIME=0x0208)
 *  - hwmon interface ("charlotte_ec"): fan0 RPM (0x027c) and board NTC
 *    temperature sensors (0x0261).
 */

#include <linux/bcd.h>
#include <linux/device.h>
#include <linux/err.h>
#include <linux/hwmon.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/rtc.h>
#include <linux/slab.h>

#define ECHUB_CMD_SET_TIME	0x0208
#define ECHUB_CMD_GET_TIME	0x0218
#define ECHUB_CMD_NTC_TEMP	0x0261
#define ECHUB_CMD_FAN_SPEED	0x027c

struct echub_ntc_desc {
	const char *label;
	u8 channel;
};

static const struct echub_ntc_desc echub_ntc_channels[] = {
	{ "soc_side",     0x05 },
	{ "type_c",       0x07 },
	{ "charger_mos",  0x08 },
	{ "ambience",     0x0f },
	{ "type_c_conn2", 0x2f },
};

struct charlotte_echub {
	struct i2c_client *client;
	struct mutex lock;
	struct rtc_device *rtc;
};

static int echub_read_reg(struct charlotte_echub *ec, u16 reg, u8 arg,
			  u8 *val, size_t len)
{
	u8 tx[4] = {
		(u8)(reg >> 8),
		(u8)(reg & 0xff),
		0x01,
		arg,
	};
	struct i2c_msg msgs[2] = {
		{
			.addr = ec->client->addr,
			.flags = 0,
			.len = sizeof(tx),
			.buf = tx,
		},
		{
			.addr = ec->client->addr,
			.flags = I2C_M_RD,
			.len = len,
			.buf = val,
		},
	};
	int ret;

	mutex_lock(&ec->lock);
	ret = i2c_transfer(ec->client->adapter, msgs, 2);
	mutex_unlock(&ec->lock);

	if (ret != 2)
		return ret < 0 ? ret : -EIO;
	if (val[0] != 0)
		return -EIO;
	if (val[1] != 1 && val[1] != 2)
		return -EINVAL;
	return 0;
}

static int echub_transfer(struct charlotte_echub *ec, u16 reg,
			  const u8 *wb, size_t wblen, u8 *rb, size_t rblen)
{
	u8 tx[3 + 32];
	u8 rx[3 + 32];
	struct i2c_msg msgs[2];
	int ret;

	if (wblen > 32 || rblen > 32)
		return -EINVAL;

	tx[0] = (u8)(reg >> 8);
	tx[1] = (u8)(reg & 0xff);
	tx[2] = (u8)wblen;
	if (wb && wblen)
		memcpy(&tx[3], wb, wblen);

	msgs[0].addr = ec->client->addr;
	msgs[0].flags = 0;
	msgs[0].len = 3 + wblen;
	msgs[0].buf = tx;

	msgs[1].addr = ec->client->addr;
	msgs[1].flags = I2C_M_RD;
	msgs[1].len = rblen ? (3 + rblen) : 2;
	msgs[1].buf = rx;

	mutex_lock(&ec->lock);
	ret = i2c_transfer(ec->client->adapter, msgs, 2);
	mutex_unlock(&ec->lock);

	if (ret != 2)
		return ret < 0 ? ret : -EIO;
	if (rx[0] != 0)
		return -EIO;
	if (rb && rblen)
		memcpy(rb, &rx[2], rblen);
	return 0;
}

/* RTC operations */
static int echub_rtc_read_time(struct device *dev, struct rtc_time *tm)
{
	struct charlotte_echub *ec = dev_get_drvdata(dev);
	u8 rb[7] = { };
	int ret;

	ret = echub_transfer(ec, ECHUB_CMD_GET_TIME, NULL, 0, rb, sizeof(rb));
	if (ret)
		return ret;

	tm->tm_sec  = bcd2bin(rb[0] & 0x7f);
	tm->tm_min  = bcd2bin(rb[1] & 0x7f);
	tm->tm_hour = bcd2bin(rb[2] & 0x3f);
	tm->tm_wday = bcd2bin(rb[3] & 0x07);
	tm->tm_mday = bcd2bin(rb[4] & 0x3f);
	tm->tm_mon  = bcd2bin(rb[5] & 0x1f) - 1;
	tm->tm_year = bcd2bin(rb[6]) + 100;

	return rtc_valid_tm(tm);
}

static int echub_rtc_set_time(struct device *dev, struct rtc_time *tm)
{
	struct charlotte_echub *ec = dev_get_drvdata(dev);
	u8 wb[7];

	if (tm->tm_year < 100 || tm->tm_year > 199)
		return -EINVAL;

	wb[0] = bin2bcd(tm->tm_sec);
	wb[1] = bin2bcd(tm->tm_min);
	wb[2] = bin2bcd(tm->tm_hour);
	wb[3] = bin2bcd(tm->tm_wday);
	wb[4] = bin2bcd(tm->tm_mday);
	wb[5] = bin2bcd(tm->tm_mon + 1);
	wb[6] = bin2bcd(tm->tm_year - 100);

	return echub_transfer(ec, ECHUB_CMD_SET_TIME, wb, sizeof(wb), NULL, 0);
}

static const struct rtc_class_ops echub_rtc_ops = {
	.read_time = echub_rtc_read_time,
	.set_time = echub_rtc_set_time,
};

/* hwmon operations */
static umode_t echub_hwmon_is_visible(const void *data,
				      enum hwmon_sensor_types type,
				      u32 attr, int channel)
{
	switch (type) {
	case hwmon_fan:
		if (channel == 0 && (attr == hwmon_fan_input || attr == hwmon_fan_label))
			return 0444;
		break;
	case hwmon_temp:
		if (channel < ARRAY_SIZE(echub_ntc_channels) &&
		    (attr == hwmon_temp_input || attr == hwmon_temp_label))
			return 0444;
		break;
	default:
		break;
	}
	return 0;
}

static int echub_hwmon_read(struct device *dev, enum hwmon_sensor_types type,
			    u32 attr, int channel, long *val)
{
	struct charlotte_echub *ec = dev_get_drvdata(dev);
	u8 buf[5] = { };
	int ret;

	if (type == hwmon_fan && attr == hwmon_fan_input && channel == 0) {
		ret = echub_read_reg(ec, ECHUB_CMD_FAN_SPEED, 0x0, buf, sizeof(buf));
		if (ret)
			return ret;
		*val = ((u16)buf[3] << 8) | buf[2];
		return 0;
	}

	if (type == hwmon_temp && attr == hwmon_temp_input &&
	    channel < ARRAY_SIZE(echub_ntc_channels)) {
		s16 raw;

		ret = echub_read_reg(ec, ECHUB_CMD_NTC_TEMP,
				     echub_ntc_channels[channel].channel,
				     buf, sizeof(buf));
		if (ret)
			return ret;
		raw = (s16)(((u16)buf[3] << 8) | buf[2]);
		*val = (long)raw * 100; /* 0.1 degC -> millidegC */
		return 0;
	}

	return -EOPNOTSUPP;
}

static int echub_hwmon_read_string(struct device *dev,
				   enum hwmon_sensor_types type,
				   u32 attr, int channel, const char **str)
{
	if (type == hwmon_fan && attr == hwmon_fan_label && channel == 0) {
		*str = "fan0";
		return 0;
	}
	if (type == hwmon_temp && attr == hwmon_temp_label &&
	    channel < ARRAY_SIZE(echub_ntc_channels)) {
		*str = echub_ntc_channels[channel].label;
		return 0;
	}
	return -EOPNOTSUPP;
}

static const struct hwmon_channel_info *const echub_hwmon_info[] = {
	HWMON_CHANNEL_INFO(fan, HWMON_F_INPUT | HWMON_F_LABEL),
	HWMON_CHANNEL_INFO(temp,
			   HWMON_T_INPUT | HWMON_T_LABEL,
			   HWMON_T_INPUT | HWMON_T_LABEL,
			   HWMON_T_INPUT | HWMON_T_LABEL,
			   HWMON_T_INPUT | HWMON_T_LABEL,
			   HWMON_T_INPUT | HWMON_T_LABEL),
	NULL
};

static const struct hwmon_ops echub_hwmon_ops = {
	.is_visible = echub_hwmon_is_visible,
	.read = echub_hwmon_read,
	.read_string = echub_hwmon_read_string,
};

static const struct hwmon_chip_info echub_chip_info = {
	.ops = &echub_hwmon_ops,
	.info = echub_hwmon_info,
};

static int charlotte_echub_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct charlotte_echub *ec;
	struct device *hwmon_dev;
	struct rtc_time tm;
	u8 fan_buf[5] = { };
	int ret;

	ec = devm_kzalloc(dev, sizeof(*ec), GFP_KERNEL);
	if (!ec)
		return -ENOMEM;

	ec->client = client;
	mutex_init(&ec->lock);
	i2c_set_clientdata(client, ec);

	ec->rtc = devm_rtc_allocate_device(dev);
	if (!IS_ERR(ec->rtc)) {
		ec->rtc->ops = &echub_rtc_ops;
		ret = devm_rtc_register_device(ec->rtc);
		if (ret)
			dev_warn(dev, "EC RTC register failed: %d\n", ret);
		else if (!echub_rtc_read_time(dev, &tm))
			dev_info(dev, "EC RTC time: %ptR\n", &tm);
	}

	hwmon_dev = devm_hwmon_device_register_with_info(dev, "charlotte_ec",
							 ec, &echub_chip_info,
							 NULL);
	if (IS_ERR(hwmon_dev))
		dev_warn(dev, "EC hwmon register failed: %ld\n",
			 PTR_ERR(hwmon_dev));

	if (!echub_read_reg(ec, ECHUB_CMD_FAN_SPEED, 0x0, fan_buf, sizeof(fan_buf)))
		dev_info(dev, "EC fan0 speed: %u RPM\n",
			 ((u16)fan_buf[3] << 8) | fan_buf[2]);
	else
		dev_info(dev, "EC hub probed at %#x (fan telemetry optional)\n",
			 client->addr);

	return 0;
}

static const struct of_device_id charlotte_echub_of_match[] = {
	{ .compatible = "huawei,charlotte-echub" },
	{ }
};
MODULE_DEVICE_TABLE(of, charlotte_echub_of_match);

static const struct i2c_device_id charlotte_echub_id[] = {
	{ "charlotte-echub" },
	{ }
};
MODULE_DEVICE_TABLE(i2c, charlotte_echub_id);

static struct i2c_driver charlotte_echub_driver = {
	.driver = {
		.name = "charlotte-echub",
		.of_match_table = charlotte_echub_of_match,
	},
	.probe = charlotte_echub_probe,
	.id_table = charlotte_echub_id,
};
module_i2c_driver(charlotte_echub_driver);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Huawei QingYun W515x Embedded Controller (echub) driver");
