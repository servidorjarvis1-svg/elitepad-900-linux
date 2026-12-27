/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _CLV_SENSOR_H_
#define _CLV_SENSOR_H_
#include <linux/types.h>

struct clv_reg {
	u16 reg;		/* 0: wait "val" ms */
	u8 val;
};

struct clv_mode {
	u16 width, height;	/* what the sensor sends */
	u16 hts, vts;
	u8 fps, bin;
	const struct clv_reg *regs;
	unsigned int nregs;
};

struct clv_sensor {
	const char *name;
	u16 id;
	u8 port, lanes, bayer;	/* bayer: enum sh_css_bayer_order */
	const struct clv_mode *modes;
	unsigned int nmodes;
	const struct clv_reg *init;
	unsigned int ninit;
	int (*exposure)(struct clv_sensor *s, unsigned int lines, unsigned int gain);
	/* gain in 1/16 */
	unsigned int max_gain;

	struct i2c_client *client;
	struct gpio_desc *reset, *pwdn;
	const struct clv_mode *mode;
	bool powered;
	const struct clv_sensor_hw *hw;
};

int clv_sensor_register(void);
void clv_sensor_unregister(void);
struct clv_sensor *clv_sensor_get(int n);
int clv_sensor_power(struct clv_sensor *s, bool on);
int clv_sensor_setup(struct clv_sensor *s, const struct clv_mode *mode);
int clv_sensor_stream(struct clv_sensor *s, bool on);
int clv_sensor_write(struct clv_sensor *s, u16 reg, u8 val);
int clv_sensor_read(struct clv_sensor *s, u16 reg);

#endif
