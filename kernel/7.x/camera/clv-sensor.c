// SPDX-License-Identifier: GPL-2.0-only
/*
 * Camera sensors of Clover Trail tablets: OV8830 (rear) and OV2720 (front)
 *
 * Supply and clock belong to the SCU. The sequence and the values are the ones
 * that the Windows drivers of the HP ElitePad 900 use; the phones of the same
 * family use others. A wrong voltage can destroy a sensor.
 */
#include <linux/acpi.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/module.h>

#include "clv-sensor.h"
#include "clv-tuning.h"
#include "clv-ov2720.h"
#include "clv-ov8830.h"

#define SCU_BASE	0xff11c000
#define SCU_CMD		0x00
#define SCU_STS		0x04
#define SCU_WBUF	0x80
#define SCU_RBUF	0x90
#define SCU_BUSY	BIT(0)
#define SCU_ERR		BIT(1)
#define SCU_MSIC	0xff
#define SCU_OSC		0xe6

#define SUPPLY_ON	0xff
#define SUPPLY_OFF	0x24
#define OSC_ON		0x07

struct clv_sensor_hw {
	u8 supply;		/* MSIC register */
	u8 osc;
	bool switch_supply;	/* otherwise leave it as the firmware did */
};

static void __iomem *scu;
static DEFINE_MUTEX(scu_lock);

static int clv_scu(u32 cmd, u32 wbuf, u8 *out)
{
	u32 sts;
	int err;

	mutex_lock(&scu_lock);
	err = readl_poll_timeout(scu + SCU_STS, sts, !(sts & SCU_BUSY), 100, 100000);
	if (!err) {
		writel(wbuf, scu + SCU_WBUF);
		writel(cmd, scu + SCU_CMD);
		err = readl_poll_timeout(scu + SCU_STS, sts, !(sts & SCU_BUSY), 100, 3000000);
	}
	if (!err && (sts & SCU_ERR))
		err = -EIO;
	if (!err && out)
		*out = readl(scu + SCU_RBUF);
	mutex_unlock(&scu_lock);
	if (err)
		pr_err("clv-isp: SCU command %08x (%08x) failed, %d\n", cmd, wbuf, err);
	return err;
}

static int clv_msic_read(u8 reg, u8 *val)
{
	return clv_scu(2 << 16 | 1 << 12 | SCU_MSIC, reg, val);
}

static int clv_msic_write(u8 reg, u8 val)
{
	return clv_scu(3 << 16 | SCU_MSIC, reg | val << 16, NULL);
}

static int clv_osc(u8 n, bool on)
{
	return clv_scu(2 << 16 | SCU_OSC, n | (on ? OSC_ON << 8 : 0), NULL);
}

int clv_sensor_write(struct clv_sensor *s, u16 reg, u8 val)
{
	u8 b[3] = { reg >> 8, reg, val };
	int n = i2c_master_send(s->client, b, 3);

	return n == 3 ? 0 : n < 0 ? n : -EIO;
}

int clv_sensor_read(struct clv_sensor *s, u16 reg)
{
	u8 a[2] = { reg >> 8, reg }, v;
	struct i2c_msg m[2] = {
		{ .addr = s->client->addr, .len = 2, .buf = a },
		{ .addr = s->client->addr, .len = 1, .buf = &v, .flags = I2C_M_RD },
	};
	int n = i2c_transfer(s->client->adapter, m, 2);

	return n == 2 ? v : n < 0 ? n : -EIO;
}

static int clv_table(struct clv_sensor *s, const struct clv_reg *r, unsigned int n)
{
	int err;

	for (; n; n--, r++) {
		if (!r->reg) {
			msleep(r->val);
			continue;
		}
		err = clv_sensor_write(s, r->reg, r->val);
		if (err) {
			dev_err(&s->client->dev, "write %04x: %d\n", r->reg, err);
			return err;
		}
		if (r->reg == 0x0103)	/* software reset */
			usleep_range(5000, 6000);
	}
	return 0;
}

/* ---- lens: AD5823 ---- */

#define VCM_MODE	0x02
#define VCM_MOVE_TIME	0x03
#define VCM_CODE_MSB	0x04
#define VCM_RING_CTRL	BIT(2)
#define VCM_CODE_LSB	0x05

static int vcm_write(struct clv_sensor *s, u8 reg, u8 val)
{
	u8 b[2] = { reg, val };
	struct i2c_msg m = { .addr = s->vcm, .len = 2, .buf = b };
	int n = i2c_transfer(s->client->adapter, &m, 1);

	return n == 1 ? 0 : n < 0 ? n : -EIO;
}

static int vcm_read(struct clv_sensor *s, u8 reg)
{
	u8 v;
	struct i2c_msg m[2] = {
		{ .addr = s->vcm, .len = 1, .buf = &reg },
		{ .addr = s->vcm, .len = 1, .buf = &v, .flags = I2C_M_RD },
	};
	int n = i2c_transfer(s->client->adapter, m, 2);

	return n == 2 ? v : n < 0 ? n : -EIO;
}

int clv_sensor_focus(struct clv_sensor *s, int pos)
{
	int err;

	if (!s->vcm || !s->powered)
		return -ENODEV;
	pos = clamp(pos, 0, 1023);
	err = vcm_write(s, VCM_CODE_MSB, VCM_RING_CTRL | pos >> 8);
	err = err ?: vcm_write(s, VCM_CODE_LSB, pos);
	if (!err)
		s->focus = pos;
	return err;
}

/* the same settings as the Windows driver */
static void vcm_init(struct clv_sensor *s)
{
	int v = vcm_read(s, VCM_MODE);

	if (v < 0 || vcm_write(s, VCM_MODE, (v & 0xc3) | 0x03) ||
	    vcm_write(s, VCM_MOVE_TIME, 0xa4) || clv_sensor_focus(s, 0))
		dev_warn(&s->client->dev, "no answer from the lens\n");
}

/* slowly: without current the lens falls to its stop and clicks */
static void vcm_park(struct clv_sensor *s)
{
	while (s->focus > 0) {
		if (clv_sensor_focus(s, s->focus - 32))
			break;
		usleep_range(1000, 1500);
	}
}

static void clv_power_off(struct clv_sensor *s)
{
	if (s->vcm)
		vcm_park(s);
	clv_osc(s->hw->osc, false);
	msleep(5);
	gpiod_set_raw_value_cansleep(s->reset, 0);
	if (s->pwdn)
		gpiod_set_raw_value_cansleep(s->pwdn, 1);
	if (s->hw->switch_supply)
		clv_msic_write(s->hw->supply, SUPPLY_OFF);
	s->powered = false;
}

int clv_sensor_power(struct clv_sensor *s, bool on)
{
	u8 v = 0;
	int err, id;

	if (on == s->powered)
		return 0;
	if (!on) {
		clv_power_off(s);
		return 0;
	}
	gpiod_set_raw_value_cansleep(s->reset, 0);
	err = clv_msic_read(s->hw->supply, &v);
	if (err)
		return err;
	if (s->hw->switch_supply && v != SUPPLY_ON) {
		err = clv_msic_write(s->hw->supply, SUPPLY_ON);
		if (err)
			return err;
		msleep(5);
	}
	s->powered = true;
	if (s->pwdn)
		gpiod_set_raw_value_cansleep(s->pwdn, 0);
	msleep(5);
	err = clv_osc(s->hw->osc, true);
	if (err)
		goto off;
	msleep(5);
	usleep_range(2000, 3000);
	gpiod_set_raw_value_cansleep(s->reset, 1);
	msleep(20);
	id = clv_sensor_read(s, 0x300a) << 8 | clv_sensor_read(s, 0x300b);
	if (id != s->id) {
		dev_err(&s->client->dev, "%s: id %04x, expected %04x\n", s->name, id, s->id);
		err = -ENODEV;
		goto off;
	}
	if (s->vcm)
		vcm_init(s);
	return 0;
off:
	clv_power_off(s);
	return err;
}

/* ---- OV8830 ---- */

static int ov8830_exposure(struct clv_sensor *s, unsigned int lines, unsigned int gain)
{
	unsigned int vts = max_t(unsigned int, s->mode->vts, lines + 14);
	int err;

	/* group hold, so that everything changes in the same frame */
	err = clv_sensor_write(s, 0x3208, 0x00);
	err = err ?: clv_sensor_write(s, 0x380e, vts >> 8);
	err = err ?: clv_sensor_write(s, 0x380f, vts);
	err = err ?: clv_sensor_write(s, 0x3500, lines >> 12);
	err = err ?: clv_sensor_write(s, 0x3501, lines >> 4);
	err = err ?: clv_sensor_write(s, 0x3502, lines << 4);
	err = err ?: clv_sensor_write(s, 0x350b, min(gain, 255u));
	err = err ?: clv_sensor_write(s, 0x3208, 0x10);
	err = err ?: clv_sensor_write(s, 0x3208, 0xa0);
	return err;
}

#define MODE(w, h, hts_, vts_, fps_, bin_, r) \
	{ .width = w, .height = h, .hts = hts_, .vts = vts_, .fps = fps_, .bin = bin_, \
	  .regs = r, .nregs = ARRAY_SIZE(r) }

static const struct clv_mode ov8830_modes[] = {
	MODE(1296, 736, 3608, 2773, 30, 1, ov8830_1296x736),
	MODE(1632, 1224, 3608, 2773, 30, 1, ov8830_1632x1224),
	MODE(1936, 1104, 3608, 2773, 30, 0, ov8830_1936x1104),
	MODE(3280, 2464, 4696, 2724, 15, 0, ov8830_3280x2464),
	MODE(848, 616, 3608, 2773, 30, 1, ov8830_848x616),
};

/* ---- OV2720 ---- */

static const struct clv_reg ov2720_init[] = {
	{ 0x0103, 0x01 }, { 0, 10 },
};

static int ov2720_exposure(struct clv_sensor *s, unsigned int lines, unsigned int gain)
{
	unsigned int vts = max_t(unsigned int, s->mode->vts, lines + 6);
	int err;

	gain = min(gain, s->max_gain);
	err = clv_sensor_write(s, 0x3208, 0x00);
	err = err ?: clv_sensor_write(s, 0x380e, vts >> 8);
	err = err ?: clv_sensor_write(s, 0x380f, vts);
	err = err ?: clv_sensor_write(s, 0x3500, lines >> 12);
	err = err ?: clv_sensor_write(s, 0x3501, lines >> 4);
	err = err ?: clv_sensor_write(s, 0x3502, lines << 4);
	err = err ?: clv_sensor_write(s, 0x3508, gain >> 8);
	err = err ?: clv_sensor_write(s, 0x3509, gain);
	err = err ?: clv_sensor_write(s, 0x3208, 0x10);
	err = err ?: clv_sensor_write(s, 0x3208, 0xa0);
	return err;
}

static const struct clv_mode ov2720_modes[] = {
	MODE(1296, 736, 2171, 1120, 30, 1, ov2720_1296x736),
	MODE(1932, 1092, 2176, 1376, 30, 0, ov2720_1932x1092),
	MODE(1936, 1094, 2260, 1244, 30, 0, ov2720_1936x1094),
	MODE(956, 546, 1800, 924, 30, 1, ov2720_956x546),
};

/* the supply is already on when the system starts, and works like that */
static const struct clv_sensor_hw ov2720_hw = { .supply = 0xd7, .osc = 2 };

static const struct clv_sensor_hw ov8830_hw = { .supply = 0xd6, .osc = 1, .switch_supply = true };

static struct clv_sensor sensors[] = {
	{
		.name = "ov8830", .id = 0x8830, .port = 0, .lanes = 4,
		.bayer = 2,	/* BGGR */
		.modes = ov8830_modes, .nmodes = ARRAY_SIZE(ov8830_modes),
		.init = ov8830_basic, .ninit = ARRAY_SIZE(ov8830_basic),
		.exposure = ov8830_exposure, .max_gain = 255, .hw = &ov8830_hw,
		.tuning = &ov8830_tuning,
		.vcm = 0x0c,
	},
	{
		.name = "ov2720", .id = 0x2720, .port = 1, .lanes = 1,
		.bayer = 2,	/* BGGR */
		.modes = ov2720_modes, .nmodes = ARRAY_SIZE(ov2720_modes),
		.init = ov2720_init, .ninit = ARRAY_SIZE(ov2720_init),
		.exposure = ov2720_exposure, .max_gain = 248, .hw = &ov2720_hw,
		.tuning = &ov2720_tuning,
		/* measured */
		.black = { 54, 141, 32, 147 },
		.lens_r = { 2335, 800 }, .lens_b = { -655, 53 },
		.full_w = 1936, .full_h = 1094,
	},
};

int clv_sensor_setup(struct clv_sensor *s, const struct clv_mode *mode)
{
	int err;

	err = clv_table(s, s->init, s->ninit);
	err = err ?: clv_table(s, mode->regs, mode->nregs);
	err = err ?: clv_sensor_write(s, 0x380c, mode->hts >> 8);
	err = err ?: clv_sensor_write(s, 0x380d, mode->hts);
	err = err ?: clv_sensor_write(s, 0x380e, mode->vts >> 8);
	err = err ?: clv_sensor_write(s, 0x380f, mode->vts);
	s->mode = mode;
	return err;
}

int clv_sensor_stream(struct clv_sensor *s, bool on)
{
	return clv_sensor_write(s, 0x0100, on);
}

struct clv_sensor *clv_sensor_get(int n)
{
	if (n < 0 || n >= ARRAY_SIZE(sensors) || !sensors[n].client)
		return NULL;
	return &sensors[n];
}

static int clv_sensor_probe(struct i2c_client *client)
{
	const struct acpi_device_id *id = acpi_match_device(client->dev.driver->acpi_match_table,
							    &client->dev);
	struct clv_sensor *s;

	if (!id || id->driver_data >= ARRAY_SIZE(sensors))
		return -ENODEV;
	s = &sensors[id->driver_data];
	/* front camera: power down is the first pin and reset the second one */
	if (id->driver_data == 1) {
		s->pwdn = devm_gpiod_get_index(&client->dev, NULL, 0, GPIOD_ASIS);
		if (IS_ERR(s->pwdn))
			return PTR_ERR(s->pwdn);
		gpiod_direction_output_raw(s->pwdn, 1);
	}
	s->reset = devm_gpiod_get_index(&client->dev, NULL, id->driver_data, GPIOD_ASIS);
	if (IS_ERR(s->reset))
		return PTR_ERR(s->reset);
	gpiod_direction_output_raw(s->reset, 0);
	s->client = client;
	i2c_set_clientdata(client, s);
	dev_info(&client->dev, "%s at %02x\n", s->name, client->addr);
	return 0;
}

static void clv_sensor_remove(struct i2c_client *client)
{
	struct clv_sensor *s = i2c_get_clientdata(client);

	clv_sensor_power(s, false);
	s->client = NULL;
}

static const struct acpi_device_id clv_sensor_ids[] = {
	{ "INTCF2A", 0 },
	{ "INTCF0B", 1 },
	{ }
};

static struct i2c_driver clv_sensor_driver = {
	.driver = {
		.name = "clv-sensor",
		.acpi_match_table = clv_sensor_ids,
	},
	.probe = clv_sensor_probe,
	.remove = clv_sensor_remove,
};

int clv_sensor_register(void)
{
	int err;

	scu = ioremap(SCU_BASE, 0x400);
	if (!scu)
		return -ENOMEM;
	err = i2c_add_driver(&clv_sensor_driver);
	if (err)
		iounmap(scu);
	return err;
}

void clv_sensor_unregister(void)
{
	i2c_del_driver(&clv_sensor_driver);
	iounmap(scu);
}
