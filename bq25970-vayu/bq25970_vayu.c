// SPDX-License-Identifier: GPL-2.0
/*
 * Clean mainline-compatible driver for TI BQ25970 switched-capacitor
 * charge pump on Xiaomi Poco X3 Pro (vayu / SM8150, i2c-0 @ 0x66).
 *
 * Register map matches downstream drivers/power/supply/ti/bq25970_reg.h.
 * Safety-first: CHG_EN defaults to 0 on probe and remove, and refuses to
 * enable unless VBUS is in valid 2:1 pump window (7500..11500 mV) and
 * VBAT is in safe window (3200..4460 mV).
 */

#include <linux/bitops.h>
#include <linux/delay.h>
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/power_supply.h>
#include <linux/regmap.h>
#include <linux/slab.h>

#define BQ2597X_REG_00		0x00	/* BAT_OVP */
#define BQ2597X_REG_05		0x05	/* AC_OVP */
#define BQ2597X_REG_06		0x06	/* BUS_OVP */
#define BQ2597X_REG_07		0x07	/* BUS_OVP_ALM */
#define BQ2597X_REG_08		0x08	/* BUS_OCP */
#define BQ2597X_REG_09		0x09	/* BUS_OCP_ALM */
#define BQ2597X_REG_0B		0x0B	/* REG_RST / WDT */
#define BQ2597X_REG_0C		0x0C	/* CHG_CTRL (CHG_EN bit 7, MS bits 6:5) */
#define BQ2597X_REG_0D		0x0D	/* INT_STAT */
#define BQ2597X_REG_0E		0x0E	/* INT_FLAG */
#define BQ2597X_REG_0F		0x0F	/* INT_MASK */
#define BQ2597X_REG_10		0x10	/* FLT_STAT */
#define BQ2597X_REG_11		0x11	/* FLT_FLAG */
#define BQ2597X_REG_12		0x12	/* FLT_MASK */
#define BQ2597X_REG_13		0x13	/* PART_INFO */
#define BQ2597X_REG_14		0x14	/* ADC_CTRL */
#define BQ2597X_REG_15		0x15	/* ADC_FN_DISABLE */
#define BQ2597X_ADC_BASE	0x16

#define BQ2597X_BAT_OVP_DIS	BIT(7)
#define BQ2597X_BAT_OVP_MASK	GENMASK(6, 0)
#define BQ2597X_BAT_OVP_BASE	3475
#define BQ2597X_BAT_OVP_LSB	25

#define BQ2597X_AC_OVP_MASK	GENMASK(2, 0)
#define BQ2597X_AC_OVP_BASE	11
#define BQ2597X_AC_OVP_LSB	1

#define BQ2597X_BUS_OVP_MASK	GENMASK(6, 0)
#define BQ2597X_BUS_OVP_BASE	5950
#define BQ2597X_BUS_OVP_LSB	50

#define BQ2597X_BUS_OCP_DIS	BIT(7)
#define BQ2597X_BUS_OCP_MASK	GENMASK(3, 0)
#define BQ2597X_BUS_OCP_BASE	1000
#define BQ2597X_BUS_OCP_LSB	250

#define BQ2597X_CHG_EN_MASK	BIT(7)
#define BQ2597X_ADC_EN_MASK	BIT(7)
#define BQ2597X_ADC_RATE_MASK	BIT(6)
#define BQ2597X_ADC_AVG_MASK	BIT(5)
#define BQ2597X_ADC_SAMPLE_MASK	GENMASK(3, 2)
#define BQ2597X_ADC_SAMPLE_13B	(2 << 2)
#define BQ2597X_DEV_ID_MASK	GENMASK(3, 0)

#define BQ2597X_DEFAULT_BAT_OVP_MV	4550
#define BQ2597X_DEFAULT_BUS_OVP_MV	12000
#define BQ2597X_DEFAULT_BUS_OCP_MA	3750
#define BQ2597X_DEFAULT_AC_OVP_V	14

enum bq2597x_adc_chan {
	ADC_IBUS = 0,
	ADC_VBUS,
	ADC_VAC,
	ADC_VOUT,
	ADC_VBAT,
	ADC_IBAT,
	ADC_TBUS,
	ADC_TBAT,
	ADC_TDIE,
	ADC_MAX_NUM,
};

struct bq25970 {
	struct device *dev;
	struct regmap *regmap;
	struct mutex lock;
	struct power_supply *psy;
	u8 dev_id;
	bool chg_enabled;
	u32 bat_ovp_mv;
	u32 bus_ovp_mv;
	u32 bus_ocp_ma;
	u32 ac_ovp_v;
};

static const struct regmap_config bq25970_regmap_config = {
	.reg_bits = 8,
	.val_bits = 8,
	.max_register = 0x2F,
};

static int bq25970_read_adc(struct bq25970 *bq, enum bq2597x_adc_chan chan, int *out)
{
	u8 buf[2];
	int ret;
	s16 raw;

	if (chan >= ADC_MAX_NUM)
		return -EINVAL;

	ret = regmap_bulk_read(bq->regmap, BQ2597X_ADC_BASE + (chan << 1), buf, 2);
	if (ret)
		return ret;

	raw = (s16)(((u16)buf[0] << 8) | buf[1]);
	*out = raw;
	return 0;
}

static int bq25970_set_chg_en(struct bq25970 *bq, bool enable)
{
	int vbus_mv = 0, vbat_mv = 0;
	int ret;

	if (enable) {
		ret = bq25970_read_adc(bq, ADC_VBUS, &vbus_mv);
		if (ret)
			return ret;
		ret = bq25970_read_adc(bq, ADC_VBAT, &vbat_mv);
		if (ret)
			return ret;

		if (vbus_mv < 7500 || vbus_mv > 11500) {
			dev_warn(bq->dev, "refuse CHG_EN: VBUS=%dmV outside 7500..11500mV\n",
				 vbus_mv);
			return -EINVAL;
		}
		if (vbat_mv < 3200 || vbat_mv > 4460) {
			dev_warn(bq->dev, "refuse CHG_EN: VBAT=%dmV outside 3200..4460mV\n",
				 vbat_mv);
			return -EINVAL;
		}
	}

	ret = regmap_update_bits(bq->regmap, BQ2597X_REG_0C,
				 BQ2597X_CHG_EN_MASK,
				 enable ? BQ2597X_CHG_EN_MASK : 0);
	if (!ret) {
		bq->chg_enabled = enable;
		if (bq->psy)
			power_supply_changed(bq->psy);
	}
	return ret;
}

static int bq25970_init_hw(struct bq25970 *bq)
{
	u8 val;
	int ret;

	/* Ensure charge pump is disabled before configuring thresholds */
	ret = regmap_update_bits(bq->regmap, BQ2597X_REG_0C,
				 BQ2597X_CHG_EN_MASK, 0);
	if (ret)
		return ret;

	/* Disable watchdog (mask bits 1:0 = 0x03 in REG_0B on BQ25970) */
	ret = regmap_update_bits(bq->regmap, BQ2597X_REG_0B, 0x04, 0x04);
	if (ret)
		return ret;

	/* BAT_OVP = 4550 mV, enabled */
	val = (clamp_t(u32, bq->bat_ovp_mv, BQ2597X_BAT_OVP_BASE, 4950) -
	       BQ2597X_BAT_OVP_BASE) / BQ2597X_BAT_OVP_LSB;
	ret = regmap_write(bq->regmap, BQ2597X_REG_00, val & BQ2597X_BAT_OVP_MASK);
	if (ret)
		return ret;

	/* AC_OVP = 14 V */
	val = clamp_t(u32, bq->ac_ovp_v, BQ2597X_AC_OVP_BASE, 17) -
	      BQ2597X_AC_OVP_BASE;
	ret = regmap_update_bits(bq->regmap, BQ2597X_REG_05,
				 BQ2597X_AC_OVP_MASK, val);
	if (ret)
		return ret;

	/* BUS_OVP = 12000 mV */
	val = (clamp_t(u32, bq->bus_ovp_mv, BQ2597X_BUS_OVP_BASE, 12300) -
	       BQ2597X_BUS_OVP_BASE) / BQ2597X_BUS_OVP_LSB;
	ret = regmap_write(bq->regmap, BQ2597X_REG_06, val & BQ2597X_BUS_OVP_MASK);
	if (ret)
		return ret;

	/* BUS_OCP = 3750 mA, enabled */
	val = (clamp_t(u32, bq->bus_ocp_ma, BQ2597X_BUS_OCP_BASE, 4750) -
	       BQ2597X_BUS_OCP_BASE) / BQ2597X_BUS_OCP_LSB;
	ret = regmap_write(bq->regmap, BQ2597X_REG_08, val & BQ2597X_BUS_OCP_MASK);
	if (ret)
		return ret;

	/* Enable all ADC channels in REG_15 (0 = enabled) */
	ret = regmap_write(bq->regmap, BQ2597X_REG_15, 0x00);
	if (ret)
		return ret;

	/* Enable continuous 13-bit averaged ADC */
	ret = regmap_write(bq->regmap, BQ2597X_REG_14,
			   BQ2597X_ADC_EN_MASK | BQ2597X_ADC_AVG_MASK |
			   BQ2597X_ADC_SAMPLE_13B);
	if (ret)
		return ret;

	return 0;
}

static enum power_supply_property bq25970_props[] = {
	POWER_SUPPLY_PROP_MANUFACTURER,
	POWER_SUPPLY_PROP_MODEL_NAME,
	POWER_SUPPLY_PROP_ONLINE,
	POWER_SUPPLY_PROP_STATUS,
	POWER_SUPPLY_PROP_HEALTH,
	POWER_SUPPLY_PROP_VOLTAGE_NOW,
	POWER_SUPPLY_PROP_CURRENT_NOW,
	POWER_SUPPLY_PROP_CONSTANT_CHARGE_VOLTAGE_MAX,
};

static int bq25970_get_prop(struct power_supply *psy,
			    enum power_supply_property psp,
			    union power_supply_propval *val)
{
	struct bq25970 *bq = power_supply_get_drvdata(psy);
	unsigned int regval;
	int tmp = 0, ret;

	mutex_lock(&bq->lock);
	switch (psp) {
	case POWER_SUPPLY_PROP_MANUFACTURER:
		val->strval = "Texas Instruments";
		ret = 0;
		break;
	case POWER_SUPPLY_PROP_MODEL_NAME:
		val->strval = "BQ25970";
		ret = 0;
		break;
	case POWER_SUPPLY_PROP_ONLINE:
		ret = bq25970_read_adc(bq, ADC_VBUS, &tmp);
		if (!ret)
			val->intval = (tmp >= 4000) ? 1 : 0;
		break;
	case POWER_SUPPLY_PROP_STATUS:
		ret = regmap_read(bq->regmap, BQ2597X_REG_0C, &regval);
		if (!ret)
			val->intval = (regval & BQ2597X_CHG_EN_MASK) ?
				POWER_SUPPLY_STATUS_CHARGING :
				POWER_SUPPLY_STATUS_NOT_CHARGING;
		break;
	case POWER_SUPPLY_PROP_HEALTH:
		ret = regmap_read(bq->regmap, BQ2597X_REG_10, &regval);
		if (!ret)
			val->intval = regval ? POWER_SUPPLY_HEALTH_OVERHEAT :
					       POWER_SUPPLY_HEALTH_GOOD;
		break;
	case POWER_SUPPLY_PROP_VOLTAGE_NOW:
		ret = bq25970_read_adc(bq, ADC_VBUS, &tmp);
		if (!ret)
			val->intval = tmp * 1000;
		break;
	case POWER_SUPPLY_PROP_CURRENT_NOW:
		ret = bq25970_read_adc(bq, ADC_IBUS, &tmp);
		if (!ret)
			val->intval = tmp * 1000;
		break;
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_VOLTAGE_MAX:
		val->intval = 4475000;
		ret = 0;
		break;
	default:
		ret = -EINVAL;
		break;
	}
	mutex_unlock(&bq->lock);
	return ret;
}

static const struct power_supply_desc bq25970_psy_desc = {
	.name = "bq25970-charger",
	.type = POWER_SUPPLY_TYPE_MAINS,
	.properties = bq25970_props,
	.num_properties = ARRAY_SIZE(bq25970_props),
	.get_property = bq25970_get_prop,
};

#define BQ_ADC_ATTR(_name, _chan)					\
static ssize_t _name##_show(struct device *dev,				\
			    struct device_attribute *attr, char *buf)	\
{									\
	struct bq25970 *bq = dev_get_drvdata(dev);			\
	int val = 0, ret;						\
	mutex_lock(&bq->lock);						\
	ret = bq25970_read_adc(bq, _chan, &val);			\
	mutex_unlock(&bq->lock);					\
	if (ret)							\
		return ret;						\
	return sysfs_emit(buf, "%d\n", val);				\
}									\
static DEVICE_ATTR_RO(_name)

BQ_ADC_ATTR(ibus_ma, ADC_IBUS);
BQ_ADC_ATTR(vbus_mv, ADC_VBUS);
BQ_ADC_ATTR(vac_mv, ADC_VAC);
BQ_ADC_ATTR(vout_mv, ADC_VOUT);
BQ_ADC_ATTR(vbat_mv, ADC_VBAT);
BQ_ADC_ATTR(ibat_ma, ADC_IBAT);
BQ_ADC_ATTR(tdie_raw, ADC_TDIE);

static ssize_t chg_en_show(struct device *dev,
			   struct device_attribute *attr, char *buf)
{
	struct bq25970 *bq = dev_get_drvdata(dev);
	unsigned int val = 0;
	int ret;

	mutex_lock(&bq->lock);
	ret = regmap_read(bq->regmap, BQ2597X_REG_0C, &val);
	mutex_unlock(&bq->lock);
	if (ret)
		return ret;
	return sysfs_emit(buf, "%d\n", !!(val & BQ2597X_CHG_EN_MASK));
}

static ssize_t chg_en_store(struct device *dev,
			    struct device_attribute *attr,
			    const char *buf, size_t count)
{
	struct bq25970 *bq = dev_get_drvdata(dev);
	bool enable;
	int ret;

	ret = kstrtobool(buf, &enable);
	if (ret)
		return ret;

	mutex_lock(&bq->lock);
	ret = bq25970_set_chg_en(bq, enable);
	mutex_unlock(&bq->lock);
	return ret ? ret : count;
}
static DEVICE_ATTR_RW(chg_en);

static ssize_t registers_show(struct device *dev,
			      struct device_attribute *attr, char *buf)
{
	struct bq25970 *bq = dev_get_drvdata(dev);
	unsigned int val;
	int addr, len = 0;

	mutex_lock(&bq->lock);
	for (addr = 0x00; addr <= 0x2A; addr++) {
		if (!regmap_read(bq->regmap, addr, &val))
			len += sysfs_emit_at(buf, len, "0x%02x: 0x%02x\n", addr, val);
	}
	mutex_unlock(&bq->lock);
	return len;
}
static DEVICE_ATTR_RO(registers);

static struct attribute *bq25970_attrs[] = {
	&dev_attr_ibus_ma.attr,
	&dev_attr_vbus_mv.attr,
	&dev_attr_vac_mv.attr,
	&dev_attr_vout_mv.attr,
	&dev_attr_vbat_mv.attr,
	&dev_attr_ibat_ma.attr,
	&dev_attr_tdie_raw.attr,
	&dev_attr_chg_en.attr,
	&dev_attr_registers.attr,
	NULL,
};
ATTRIBUTE_GROUPS(bq25970);

static int bq25970_probe(struct i2c_client *client)
{
	struct power_supply_config psy_cfg = {};
	struct bq25970 *bq;
	unsigned int part;
	int ret;

	bq = devm_kzalloc(&client->dev, sizeof(*bq), GFP_KERNEL);
	if (!bq)
		return -ENOMEM;

	bq->dev = &client->dev;
	mutex_init(&bq->lock);
	i2c_set_clientdata(client, bq);

	bq->regmap = devm_regmap_init_i2c(client, &bq25970_regmap_config);
	if (IS_ERR(bq->regmap))
		return PTR_ERR(bq->regmap);

	ret = regmap_read(bq->regmap, BQ2597X_REG_13, &part);
	if (ret)
		return dev_err_probe(&client->dev, ret, "failed to read PART_INFO\n");

	bq->dev_id = part & BQ2597X_DEV_ID_MASK;
	bq->bat_ovp_mv = BQ2597X_DEFAULT_BAT_OVP_MV;
	bq->bus_ovp_mv = BQ2597X_DEFAULT_BUS_OVP_MV;
	bq->bus_ocp_ma = BQ2597X_DEFAULT_BUS_OCP_MA;
	bq->ac_ovp_v = BQ2597X_DEFAULT_AC_OVP_V;

	ret = bq25970_init_hw(bq);
	if (ret)
		return dev_err_probe(&client->dev, ret, "hardware init failed\n");

	psy_cfg.drv_data = bq;
	psy_cfg.fwnode = dev_fwnode(&client->dev);
	bq->psy = devm_power_supply_register(&client->dev, &bq25970_psy_desc, &psy_cfg);
	if (IS_ERR(bq->psy))
		return PTR_ERR(bq->psy);

	dev_info(&client->dev, "BQ25970 charge pump ready (part=0x%02x, dev_id=0x%x)\n",
		 part, bq->dev_id);
	return 0;
}

static void bq25970_remove(struct i2c_client *client)
{
	struct bq25970 *bq = i2c_get_clientdata(client);

	if (bq) {
		mutex_lock(&bq->lock);
		regmap_update_bits(bq->regmap, BQ2597X_REG_0C,
				   BQ2597X_CHG_EN_MASK, 0);
		mutex_unlock(&bq->lock);
	}
}

static const struct of_device_id bq25970_of_match[] = {
	{ .compatible = "ti,bq2597x-standalone" },
	{ .compatible = "ti,bq25970" },
	{},
};
MODULE_DEVICE_TABLE(of, bq25970_of_match);

static const struct i2c_device_id bq25970_id[] = {
	{ "bq25970" },
	{},
};
MODULE_DEVICE_TABLE(i2c, bq25970_id);

static struct i2c_driver bq25970_driver = {
	.driver = {
		.name = "bq25970-vayu",
		.of_match_table = bq25970_of_match,
		.dev_groups = bq25970_groups,
	},
	.probe = bq25970_probe,
	.remove = bq25970_remove,
	.id_table = bq25970_id,
};
module_i2c_driver(bq25970_driver);

MODULE_DESCRIPTION("TI BQ25970 charge pump driver for Poco X3 Pro (vayu)");
MODULE_LICENSE("GPL");
