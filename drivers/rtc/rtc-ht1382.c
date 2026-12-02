// SPDX-License-Identifier: GPL-2.0-only
/*
 * Holtek HT1382 I2C Real-Time Clock driver
 */

#include <linux/bcd.h>
#include <linux/bitfield.h>
#include <linux/bits.h>
#include <linux/i2c.h>
#include <linux/interrupt.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/property.h>
#include <linux/regmap.h>
#include <linux/rtc.h>

#define HT1382_REG_SEC		0x00
#define HT1382_REG_MIN		0x01
#define HT1382_REG_HOUR		0x02
#define HT1382_REG_DATE		0x03
#define HT1382_REG_MONTH	0x04
#define HT1382_REG_DAY		0x05
#define HT1382_REG_YEAR		0x06
#define HT1382_REG_ST1		0x07
#define HT1382_REG_ST2		0x08
#define HT1382_REG_INT1		0x09
#define HT1382_REG_AL_SEC	0x0a
#define HT1382_REG_AL_MIN	0x0b
#define HT1382_REG_AL_HOUR	0x0c
#define HT1382_REG_AL_DATE	0x0d
#define HT1382_REG_AL_MONTH	0x0e
#define HT1382_REG_AL_DAY	0x0f
#define HT1382_REG_DT		0x10
#define HT1382_REG_USR_END	0x14

/* Seconds register (0x00) */
#define HT1382_SEC_CH		BIT(7)
#define HT1382_SEC_MASK		GENMASK(6, 0)

/* Minutes register (0x01) */
#define HT1382_MIN_MASK		GENMASK(6, 0)

/* Hours register (0x02) */
#define HT1382_HOUR_24H		BIT(7)
#define HT1382_HOUR_PM		BIT(5)
#define HT1382_HOUR_12H_MASK	GENMASK(4, 0)
#define HT1382_HOUR_24H_MASK	GENMASK(5, 0)

/* Date / Month / Day registers (0x03 - 0x05) */
#define HT1382_DATE_MASK	GENMASK(5, 0)
#define HT1382_MONTH_MASK	GENMASK(4, 0)
#define HT1382_DAY_MASK		GENMASK(2, 0)

/* Status 1 register (0x07) */
#define HT1382_ST1_WP		BIT(7)

/* Status 2 register (0x08) */
#define HT1382_ST2_ARE		BIT(7)
#define HT1382_ST2_EWE		BIT(4)
#define HT1382_ST2_EB		BIT(3)
#define HT1382_ST2_AI		BIT(2)
#define HT1382_ST2_BE		BIT(1)

/* Interrupt 1 register (0x09) */
#define HT1382_INT1_IME		BIT(7)
#define HT1382_INT1_AE		BIT(6)
#define HT1382_INT1_LPM		BIT(5)
#define HT1382_INT1_OEOBM	BIT(4)
#define HT1382_INT1_FO_MASK	GENMASK(3, 0)

/* Alarm register enable bit (0x0a - 0x0f) */
#define HT1382_AL_EN		BIT(7)

struct ht1382 {
	struct regmap *regmap;
	struct rtc_device *rtc;
};

static const struct regmap_config ht1382_regmap_config = {
	.reg_bits = 8,
	.val_bits = 8,
	.max_register = HT1382_REG_USR_END,
};

static int ht1382_write_protect(struct ht1382 *ht1382, bool protect)
{
	return regmap_write(ht1382->regmap, HT1382_REG_ST1,
			    protect ? HT1382_ST1_WP : 0);
}

static int ht1382_read_time(struct device *dev, struct rtc_time *tm)
{
	struct ht1382 *ht1382 = dev_get_drvdata(dev);
	u8 regs[7];
	int ret;

	ret = regmap_bulk_read(ht1382->regmap, HT1382_REG_SEC, regs,
			       sizeof(regs));
	if (ret)
		return ret;

	if (regs[HT1382_REG_SEC] & HT1382_SEC_CH) {
		dev_warn(dev, "oscillator halted, time is invalid\n");
		return -EINVAL;
	}

	tm->tm_sec = bcd2bin(regs[HT1382_REG_SEC] & HT1382_SEC_MASK);
	tm->tm_min = bcd2bin(regs[HT1382_REG_MIN] & HT1382_MIN_MASK);

	if (regs[HT1382_REG_HOUR] & HT1382_HOUR_24H) {
		tm->tm_hour = bcd2bin(regs[HT1382_REG_HOUR] &
				      HT1382_HOUR_24H_MASK);
	} else {
		tm->tm_hour = bcd2bin(regs[HT1382_REG_HOUR] &
				      HT1382_HOUR_12H_MASK);
		if (tm->tm_hour == 12)
			tm->tm_hour = 0;
		if (regs[HT1382_REG_HOUR] & HT1382_HOUR_PM)
			tm->tm_hour += 12;
	}

	tm->tm_mday = bcd2bin(regs[HT1382_REG_DATE] & HT1382_DATE_MASK);
	tm->tm_mon = bcd2bin(regs[HT1382_REG_MONTH] & HT1382_MONTH_MASK) - 1;
	tm->tm_wday = (regs[HT1382_REG_DAY] & HT1382_DAY_MASK);
	if (tm->tm_wday > 0)
		tm->tm_wday -= 1;
	tm->tm_year = bcd2bin(regs[HT1382_REG_YEAR]) + 100;

	return rtc_valid_tm(tm);
}

static int ht1382_set_time(struct device *dev, struct rtc_time *tm)
{
	struct ht1382 *ht1382 = dev_get_drvdata(dev);
	u8 regs[7];
	int ret;

	regs[HT1382_REG_SEC] = bin2bcd(tm->tm_sec) & HT1382_SEC_MASK;
	regs[HT1382_REG_MIN] = bin2bcd(tm->tm_min) & HT1382_MIN_MASK;
	regs[HT1382_REG_HOUR] = (bin2bcd(tm->tm_hour) & HT1382_HOUR_24H_MASK) |
				HT1382_HOUR_24H;
	regs[HT1382_REG_DATE] = bin2bcd(tm->tm_mday) & HT1382_DATE_MASK;
	regs[HT1382_REG_MONTH] = bin2bcd(tm->tm_mon + 1) & HT1382_MONTH_MASK;
	regs[HT1382_REG_DAY] = (tm->tm_wday + 1) & HT1382_DAY_MASK;
	regs[HT1382_REG_YEAR] = bin2bcd(tm->tm_year - 100);

	ret = ht1382_write_protect(ht1382, false);
	if (ret)
		return ret;

	ret = regmap_bulk_write(ht1382->regmap, HT1382_REG_SEC, regs,
				sizeof(regs));

	ht1382_write_protect(ht1382, true);
	return ret;
}

static int ht1382_read_alarm(struct device *dev, struct rtc_wkalrm *alrm)
{
	struct ht1382 *ht1382 = dev_get_drvdata(dev);
	unsigned int st2, int1;
	u8 regs[5];
	int ret;

	ret = regmap_bulk_read(ht1382->regmap, HT1382_REG_AL_SEC, regs,
			       sizeof(regs));
	if (ret)
		return ret;

	ret = regmap_read(ht1382->regmap, HT1382_REG_ST2, &st2);
	if (ret)
		return ret;

	ret = regmap_read(ht1382->regmap, HT1382_REG_INT1, &int1);
	if (ret)
		return ret;

	alrm->time.tm_sec = bcd2bin(regs[0] & HT1382_SEC_MASK);
	alrm->time.tm_min = bcd2bin(regs[1] & HT1382_MIN_MASK);
	alrm->time.tm_hour = bcd2bin(regs[2] & HT1382_HOUR_24H_MASK);
	alrm->time.tm_mday = bcd2bin(regs[3] & HT1382_DATE_MASK);
	alrm->time.tm_mon = bcd2bin(regs[4] & HT1382_MONTH_MASK) - 1;

	alrm->enabled = !!(int1 & HT1382_INT1_AE);
	alrm->pending = !!(st2 & HT1382_ST2_AI);

	return 0;
}

static int ht1382_alarm_irq_enable(struct device *dev, unsigned int enabled)
{
	struct ht1382 *ht1382 = dev_get_drvdata(dev);
	int ret;

	ret = ht1382_write_protect(ht1382, false);
	if (ret)
		return ret;

	/* Clear any pending alarm flag */
	ret = regmap_clear_bits(ht1382->regmap, HT1382_REG_ST2, HT1382_ST2_AI);
	if (ret)
		goto out;

	/* Single-shot alarm mode; disable FOUT since FOUT overrides alarm */
	if (enabled)
		ret = regmap_update_bits(ht1382->regmap, HT1382_REG_INT1,
					 HT1382_INT1_IME | HT1382_INT1_AE |
					 HT1382_INT1_FO_MASK,
					 HT1382_INT1_AE);
	else
		ret = regmap_clear_bits(ht1382->regmap, HT1382_REG_INT1,
					HT1382_INT1_AE);

out:
	ht1382_write_protect(ht1382, true);
	return ret;
}

static int ht1382_set_alarm(struct device *dev, struct rtc_wkalrm *alrm)
{
	struct ht1382 *ht1382 = dev_get_drvdata(dev);
	u8 regs[6];
	int ret;

	regs[0] = (bin2bcd(alrm->time.tm_sec) & HT1382_SEC_MASK) | HT1382_AL_EN;
	regs[1] = (bin2bcd(alrm->time.tm_min) & HT1382_MIN_MASK) | HT1382_AL_EN;
	regs[2] = (bin2bcd(alrm->time.tm_hour) & HT1382_HOUR_24H_MASK) |
		  HT1382_AL_EN;
	regs[3] = (bin2bcd(alrm->time.tm_mday) & HT1382_DATE_MASK) |
		  HT1382_AL_EN;
	regs[4] = (bin2bcd(alrm->time.tm_mon + 1) & HT1382_MONTH_MASK) |
		  HT1382_AL_EN;
	regs[5] = 0; /* Do not match day-of-week */

	ret = ht1382_write_protect(ht1382, false);
	if (ret)
		return ret;

	ret = regmap_bulk_write(ht1382->regmap, HT1382_REG_AL_SEC, regs,
				sizeof(regs));
	ht1382_write_protect(ht1382, true);
	if (ret)
		return ret;

	return ht1382_alarm_irq_enable(dev, alrm->enabled);
}

static irqreturn_t ht1382_irq(int irq, void *dev_id)
{
	struct ht1382 *ht1382 = dev_id;
	unsigned int st2;
	int ret;

	ret = regmap_read(ht1382->regmap, HT1382_REG_ST2, &st2);
	if (ret || !(st2 & HT1382_ST2_AI))
		return IRQ_NONE;

	ht1382_write_protect(ht1382, false);
	regmap_clear_bits(ht1382->regmap, HT1382_REG_ST2, HT1382_ST2_AI);
	ht1382_write_protect(ht1382, true);

	rtc_update_irq(ht1382->rtc, 1, RTC_IRQF | RTC_AF);
	return IRQ_HANDLED;
}

static const struct rtc_class_ops ht1382_rtc_ops = {
	.read_time = ht1382_read_time,
	.set_time = ht1382_set_time,
	.read_alarm = ht1382_read_alarm,
	.set_alarm = ht1382_set_alarm,
	.alarm_irq_enable = ht1382_alarm_irq_enable,
};

static int ht1382_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct ht1382 *ht1382;
	int ret;

	ht1382 = devm_kzalloc(dev, sizeof(*ht1382), GFP_KERNEL);
	if (!ht1382)
		return -ENOMEM;

	ht1382->regmap = devm_regmap_init_i2c(client, &ht1382_regmap_config);
	if (IS_ERR(ht1382->regmap))
		return dev_err_probe(dev, PTR_ERR(ht1382->regmap),
				     "failed to initialize regmap\n");

	dev_set_drvdata(dev, ht1382);

	ht1382->rtc = devm_rtc_allocate_device(dev);
	if (IS_ERR(ht1382->rtc))
		return PTR_ERR(ht1382->rtc);

	ht1382->rtc->ops = &ht1382_rtc_ops;
	ht1382->rtc->range_min = RTC_TIMESTAMP_BEGIN_2000;
	ht1382->rtc->range_max = RTC_TIMESTAMP_END_2099;

	if (client->irq > 0) {
		ret = devm_request_threaded_irq(dev, client->irq, NULL,
						ht1382_irq,
						IRQF_TRIGGER_LOW | IRQF_ONESHOT,
						dev_name(dev), ht1382);
		if (ret)
			return dev_err_probe(dev, ret,
					     "failed to request irq %d\n",
					     client->irq);
	} else if (!device_property_read_bool(dev, "wakeup-source")) {
		clear_bit(RTC_FEATURE_ALARM, ht1382->rtc->features);
	}

	return devm_rtc_register_device(ht1382->rtc);
}

static const struct i2c_device_id ht1382_id[] = {
	{ "ht1382" },
	{ }
};
MODULE_DEVICE_TABLE(i2c, ht1382_id);

static const struct of_device_id ht1382_of_match[] = {
	{ .compatible = "holtek,ht1382" },
	{ .compatible = "zyxel,rtc" },
	{ }
};
MODULE_DEVICE_TABLE(of, ht1382_of_match);

static struct i2c_driver ht1382_driver = {
	.driver = {
		.name = "rtc-ht1382",
		.of_match_table = ht1382_of_match,
	},
	.probe = ht1382_probe,
	.id_table = ht1382_id,
};
module_i2c_driver(ht1382_driver);

MODULE_DESCRIPTION("Holtek HT1382 I2C RTC driver");
MODULE_LICENSE("GPL");
