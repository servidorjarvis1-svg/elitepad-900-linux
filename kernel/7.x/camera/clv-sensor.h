/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _CLV_SENSOR_H_
#define _CLV_SENSOR_H_
#include <linux/types.h>
#include "sh_css.h"

struct clv_reg {
	u16 reg;		/* 0: wait "val" ms */
	u8 val;
};

/* settings of the ISP that depend on the gain: ISO 100, 200, 400, 800, 1600 */
struct clv_tuning {
	u16 ob[5], dp_thres[5], dp_gain[5];
	u16 bnr[5], ynr[5], dir[5], cb[5], cr[5];
	u16 ee[5], ee_noise[5], ee_detail[5];
	u16 gc_k1, gc_k2;
	struct sh_css_macc_table macc;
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
	u16 vcm;		/* I2C address of the AD5823 that moves the lens, or 0 */
	int focus;
	const struct clv_sensor_hw *hw;
	const struct clv_tuning *tuning;
	/*
	 * Colour of the lens towards the corners: gain = 1 + a x + b x^2, where x is
	 * the squared distance to the centre, 1 in the corners. In 1/4096.
	 */
	s16 lens_r[2], lens_b[2];
	u16 full_w, full_h;	/* the area that x refers to; 0: nothing known */
	u16 black[4];		/* Gr, R, B, Gb: added to the black level, 64 = 1 of 1023 */
};

int clv_sensor_register(void);
void clv_sensor_unregister(void);
struct clv_sensor *clv_sensor_get(int n);
int clv_sensor_power(struct clv_sensor *s, bool on);
int clv_sensor_setup(struct clv_sensor *s, const struct clv_mode *mode);
int clv_sensor_focus(struct clv_sensor *s, int pos);	/* 0 far, 1023 near */
int clv_sensor_stream(struct clv_sensor *s, bool on);
int clv_sensor_write(struct clv_sensor *s, u16 reg, u8 val);
int clv_sensor_read(struct clv_sensor *s, u16 reg);

#endif
