/* SPDX-License-Identifier: MIT */
/*
 * ST7305 driver for the W420HC018MONO-12Z 4.2" reflective mono LCD
 *
 * Copyright (C) 2025-2026 Zheng Hua <hua.zheng@embeddedboys.com>
 */

#include <stdlib.h>
#include <string.h>

#include "pico/stdlib.h"
#include "pico/time.h"
#include "hardware/gpio.h"
#include "hardware/spi.h"

#include "st7305.h"

/* Window for the W420 panel: 25 bands x 12 sources, 200 row pairs. */
#define ST7305_CASET_START	0x12
#define ST7305_CASET_END	0x2A
#define ST7305_RASET_START	0x00
#define ST7305_RASET_END	0xC7

/* MIPI DCS commands used outside the init table. */
#define ST7305_SLPIN		0x10
#define ST7305_SLPOUT		0x11
#define ST7305_INVOFF		0x20
#define ST7305_INVON		0x21
#define ST7305_DISPOFF		0x28
#define ST7305_DISPON		0x29
#define ST7305_CASET		0x2A
#define ST7305_RASET		0x2B
#define ST7305_RAMWR		0x2C

static struct st7305 *st7305_te_dev;

/* Voltage tables for the W420 init sequence. */
static const uint8_t st7305_vshp[] = {0x41, 0x41, 0x41, 0x41};
static const uint8_t st7305_vslp[] = {0x19, 0x19, 0x19, 0x19};
static const uint8_t st7305_vshn[] = {0x41, 0x41, 0x41, 0x41};
static const uint8_t st7305_vsln[] = {0x19, 0x19, 0x19, 0x19};

/* Update period gate EQ control in HPM / LPM. */
static const uint8_t st7305_gate_eq_hpm[] = {
	0xE5, 0xF6, 0x05, 0x46, 0x77, 0x77, 0x77, 0x77, 0x76, 0x45,
};
static const uint8_t st7305_gate_eq_lpm[] = {
	0x05, 0x46, 0x77, 0x77, 0x77, 0x77, 0x76, 0x45,
};

/* Gate timing setting. */
static const uint8_t st7305_gate_timing[] = {0x32, 0x03, 0x1F};

/* ========== low level SPI ========== */

static inline void st7305_cs_select(struct st7305 *st7305)
{
	gpio_put(st7305->config.cs_pin, 0);
}

static inline void st7305_cs_deselect(struct st7305 *st7305)
{
	gpio_put(st7305->config.cs_pin, 1);
}

static inline void st7305_dc_command(struct st7305 *st7305)
{
	gpio_put(st7305->config.dc_pin, 0);
}

static inline void st7305_dc_data(struct st7305 *st7305)
{
	gpio_put(st7305->config.dc_pin, 1);
}

static void st7305_write_cmd_data(struct st7305 *st7305, uint8_t cmd,
				  const uint8_t *data, size_t len)
{
	st7305_dc_command(st7305);
	st7305_cs_select(st7305);
	spi_write_blocking(st7305->config.spi, &cmd, 1);

	if (len) {
		st7305_dc_data(st7305);
		spi_write_blocking(st7305->config.spi, data, len);
	}

	st7305_cs_deselect(st7305);
}

static void st7305_write_cmd(struct st7305 *st7305, uint8_t cmd)
{
	st7305_write_cmd_data(st7305, cmd, NULL, 0);
}

/* ========== TE ========== */

static void st7305_te_isr(uint gpio, uint32_t events)
{
	struct st7305 *st7305 = st7305_te_dev;

	(void)events;

	if (st7305 && gpio == st7305->config.te_pin)
		st7305->te_frames++;
}

uint32_t st7305_te_count(const struct st7305 *st7305)
{
	return st7305->te_frames;
}

uint32_t st7305_te_take_count(struct st7305 *st7305)
{
	uint32_t count;

	gpio_set_irq_enabled(st7305->config.te_pin, GPIO_IRQ_EDGE_RISE,
			     false);

	count = st7305->te_frames;
	st7305->te_frames = 0;

	gpio_set_irq_enabled(st7305->config.te_pin, GPIO_IRQ_EDGE_RISE,
			     true);

	return count;
}

void st7305_te_reset(struct st7305 *st7305)
{
	(void)st7305_te_take_count(st7305);
}

bool st7305_wait_te(struct st7305 *st7305, uint32_t timeout_us)
{
	absolute_time_t deadline = make_timeout_time_us(timeout_us);
	uint32_t seq = st7305->te_frames;

	do {
		if (st7305->te_frames != seq)
			return true;
	} while (!best_effort_wfe_or_timeout(deadline));

	return false;
}

/* ========== panel init ========== */

void st7305_reset(struct st7305 *st7305)
{
	gpio_put(st7305->config.res_pin, 1);
	sleep_ms(10);
	gpio_put(st7305->config.res_pin, 0);
	sleep_ms(10);
	gpio_put(st7305->config.res_pin, 1);
	sleep_ms(10);
}

void st7305_display_on(struct st7305 *st7305)
{
	st7305_write_cmd(st7305, ST7305_DISPON);
}

void st7305_display_off(struct st7305 *st7305)
{
	st7305_write_cmd(st7305, ST7305_DISPOFF);
}

void st7305_sleep(struct st7305 *st7305, bool enable)
{
	st7305_write_cmd(st7305, enable ? ST7305_SLPIN : ST7305_SLPOUT);
	sleep_ms(enable ? 100 : 120);
}

void st7305_set_inversion(struct st7305 *st7305, bool on)
{
	st7305_write_cmd(st7305, on ? ST7305_INVON : ST7305_INVOFF);
}

void st7305_init(struct st7305 *st7305, const struct st7305_config *config)
{
	uint8_t caset[] = {ST7305_CASET_START, ST7305_CASET_END};
	uint8_t raset[] = {ST7305_RASET_START, ST7305_RASET_END};

	st7305->config = *config;
	st7305->dirty = false;
	st7305->dirty_y0 = 0;
	st7305->dirty_y1 = 0;
	st7305->te_frames = 0;
	memset(st7305->fb, 0x00, sizeof(st7305->fb)); /* white, inversion off */

	spi_init(st7305->config.spi, st7305->config.baudrate);
	spi_set_format(st7305->config.spi, 8, SPI_CPOL_0, SPI_CPHA_0,
		       SPI_MSB_FIRST);
	gpio_set_function(st7305->config.sck_pin, GPIO_FUNC_SPI);
	gpio_set_function(st7305->config.mosi_pin, GPIO_FUNC_SPI);

	gpio_init(st7305->config.cs_pin);
	gpio_set_dir(st7305->config.cs_pin, GPIO_OUT);
	gpio_put(st7305->config.cs_pin, 1);

	gpio_init(st7305->config.dc_pin);
	gpio_set_dir(st7305->config.dc_pin, GPIO_OUT);

	gpio_init(st7305->config.res_pin);
	gpio_set_dir(st7305->config.res_pin, GPIO_OUT);

	gpio_init(st7305->config.te_pin);
	gpio_set_dir(st7305->config.te_pin, GPIO_IN);
	gpio_pull_down(st7305->config.te_pin);	/* avoids noise edges if TE floats */

	st7305_te_dev = st7305;
	gpio_set_irq_enabled_with_callback(st7305->config.te_pin,
					   GPIO_IRQ_EDGE_RISE, true,
					   &st7305_te_isr);

	st7305_reset(st7305);

	/*
	 * Init table for W420HC018MONO-12Z, from the known working
	 * ST7305_RLCD_Demo; C0/C2/C4/C5 voltage values also match the
	 * w420hc018mono_12z entry of st7305-kernel-drivers.
	 */
	st7305_write_cmd_data(st7305, 0xD6,
			      (const uint8_t[]){0x17, 0x02}, 2); /* NVM load */
	st7305_write_cmd_data(st7305, 0xD1,
			      (const uint8_t[]){0x01}, 1); /* booster enable */
	st7305_write_cmd_data(st7305, 0xC0,
			      (const uint8_t[]){0x11, 0x04}, 2); /* VGH/VGL */
	st7305_write_cmd_data(st7305, 0xC1, st7305_vshp,
			      sizeof(st7305_vshp));
	st7305_write_cmd_data(st7305, 0xC2, st7305_vslp,
			      sizeof(st7305_vslp));
	st7305_write_cmd_data(st7305, 0xC4, st7305_vshn,
			      sizeof(st7305_vshn));
	st7305_write_cmd_data(st7305, 0xC5, st7305_vsln,
			      sizeof(st7305_vsln));
	st7305_write_cmd_data(st7305, 0xD8,
			      (const uint8_t[]){0xA6, 0xE9}, 2); /* OSC */
	st7305_write_cmd_data(st7305, 0xB2,
			      (const uint8_t[]){0x12}, 1); /* HPM 32Hz/LPM 1Hz */

	st7305_write_cmd_data(st7305, 0xB3, st7305_gate_eq_hpm,
			      sizeof(st7305_gate_eq_hpm));
	st7305_write_cmd_data(st7305, 0xB4, st7305_gate_eq_lpm,
			      sizeof(st7305_gate_eq_lpm));
	st7305_write_cmd_data(st7305, 0x62, st7305_gate_timing,
			      sizeof(st7305_gate_timing));
	st7305_write_cmd_data(st7305, 0xB7,
			      (const uint8_t[]){0x13}, 1); /* source EQ */
	st7305_write_cmd_data(st7305, 0xB0,
			      (const uint8_t[]){0x64}, 1); /* 400 gate lines */

	st7305_write_cmd(st7305, ST7305_SLPOUT); /* sleep out */
	sleep_ms(255);

	st7305_write_cmd_data(st7305, 0xC9,
			      (const uint8_t[]){0x00}, 1); /* source voltage */
	st7305_write_cmd_data(st7305, 0x36,
			      (const uint8_t[]){0x48}, 1); /* MX=1, DO=1 */
	st7305_write_cmd_data(st7305, 0x3A,
			      (const uint8_t[]){0x11}, 1); /* 24-bit write */
	st7305_write_cmd_data(st7305, 0xB9,
			      (const uint8_t[]){0x20}, 1); /* mono gamma */
	st7305_write_cmd_data(st7305, 0xB8,
			      (const uint8_t[]){0x29}, 1); /* inversion mode */
	st7305_write_cmd(st7305, ST7305_INVOFF); /* inversion off */

	st7305_write_cmd_data(st7305, ST7305_CASET, caset, sizeof(caset));
	st7305_write_cmd_data(st7305, ST7305_RASET, raset, sizeof(raset));

	st7305_write_cmd_data(st7305, 0x35,
			      (const uint8_t[]){0x00}, 1); /* TE: V-blank */
	st7305_write_cmd_data(st7305, 0xD0,
			      (const uint8_t[]){0xFF}, 1); /* auto power down */
	st7305_write_cmd(st7305, 0x38); /* high power mode */
	st7305_write_cmd(st7305, ST7305_DISPON);

	/* start with a clean white panel */
	st7305_clear(st7305, false);
	st7305_flush(st7305);
}

/* ========== dirty tracking ========== */

static void st7305_mark_dirty(struct st7305 *st7305, int y)
{
	if (!st7305->dirty) {
		st7305->dirty_y0 = y;
		st7305->dirty_y1 = y;
		st7305->dirty = true;
		return;
	}

	if (y < st7305->dirty_y0)
		st7305->dirty_y0 = y;
	if (y > st7305->dirty_y1)
		st7305->dirty_y1 = y;
}

/* ========== drawing ========== */

static bool st7305_is_landscape(const struct st7305 *st7305)
{
	return st7305->config.rotation == ST7305_ROTATION_90 ||
	       st7305->config.rotation == ST7305_ROTATION_270;
}

int st7305_width(const struct st7305 *st7305)
{
	return st7305_is_landscape(st7305) ? ST7305_HEIGHT : ST7305_WIDTH;
}

int st7305_height(const struct st7305 *st7305)
{
	return st7305_is_landscape(st7305) ? ST7305_WIDTH : ST7305_HEIGHT;
}

void st7305_draw_pixel(struct st7305 *st7305, int x, int y, bool black)
{
	uint8_t *cell;
	uint8_t mask, old, val;
	unsigned int bit;
	int logical_x = x;

	if ((unsigned int)x >= (unsigned int)st7305_width(st7305) ||
	    (unsigned int)y >= (unsigned int)st7305_height(st7305))
		return;

	switch (st7305->config.rotation) {
	case ST7305_ROTATION_90:
		x = y;
		y = ST7305_HEIGHT - 1 - logical_x;
		break;
	case ST7305_ROTATION_180:
		x = ST7305_WIDTH - 1 - x;
		y = ST7305_HEIGHT - 1 - y;
		break;
	case ST7305_ROTATION_270:
		x = ST7305_WIDTH - 1 - y;
		y = logical_x;
		break;
	case ST7305_ROTATION_0:
		break;
	}

	cell = &st7305->fb[(y >> 1) * ST7305_PAGE_BYTES + (x >> 2)];
	bit = ((x & 3) << 1) | (y & 1);
	mask = 1u << (7 - bit);
	old = *cell;
	val = black ? old | mask : old & ~mask;

	if (val == old)
		return;

	*cell = val;
	st7305_mark_dirty(st7305, y);
}

void st7305_clear(struct st7305 *st7305, bool black)
{
	memset(st7305->fb, black ? 0xFF : 0x00, sizeof(st7305->fb));
	st7305->dirty_y0 = 0;
	st7305->dirty_y1 = ST7305_HEIGHT - 1;
	st7305->dirty = true;
}

void st7305_fill_rect(struct st7305 *st7305, int x, int y, int w, int h,
		      bool black)
{
	int xx, yy;

	for (yy = y; yy < y + h; yy++)
		for (xx = x; xx < x + w; xx++)
			st7305_draw_pixel(st7305, xx, yy, black);
}

void st7305_draw_line(struct st7305 *st7305, int x0, int y0, int x1, int y1,
		      bool black)
{
	int dx = abs(x1 - x0);
	int sx = x0 < x1 ? 1 : -1;
	int dy = -abs(y1 - y0);
	int sy = y0 < y1 ? 1 : -1;
	int err = dx + dy;

	for (;;) {
		int e2 = 2 * err;

		st7305_draw_pixel(st7305, x0, y0, black);
		if (x0 == x1 && y0 == y1)
			break;

		if (e2 >= dy) {
			err += dy;
			x0 += sx;
		}
		if (e2 <= dx) {
			err += dx;
			y0 += sy;
		}
	}
}

void st7305_draw_frame(struct st7305 *st7305, int x, int y, int w, int h,
		       bool black)
{
	st7305_draw_line(st7305, x, y, x + w - 1, y, black);
	st7305_draw_line(st7305, x, y + h - 1, x + w - 1, y + h - 1, black);
	st7305_draw_line(st7305, x, y, x, y + h - 1, black);
	st7305_draw_line(st7305, x + w - 1, y, x + w - 1, y + h - 1, black);
}

uint8_t *st7305_framebuffer(struct st7305 *st7305)
{
	return st7305->fb;
}

/* ========== flush ========== */

static void st7305_flush_rows(struct st7305 *st7305, int y0, int y1)
{
	uint8_t caset[] = {ST7305_CASET_START, ST7305_CASET_END};
	uint8_t raset[] = {0, 0};
	uint8_t cmd = ST7305_RAMWR;
	int row_start, row_end;
	size_t len;

	if (y0 < 0)
		y0 = 0;
	if (y1 > ST7305_HEIGHT - 1)
		y1 = ST7305_HEIGHT - 1;
	if (y1 < y0)
		return;

	row_start = y0 >> 1;
	row_end = y1 >> 1;
	raset[0] = row_start;
	raset[1] = row_end;

	st7305_write_cmd_data(st7305, ST7305_CASET, caset, sizeof(caset));
	st7305_write_cmd_data(st7305, ST7305_RASET, raset, sizeof(raset));

	/* CS must stay low from RAMWR through the last data byte. */
	st7305_dc_command(st7305);
	st7305_cs_select(st7305);

	spi_write_blocking(st7305->config.spi, &cmd, 1);

	st7305_dc_data(st7305);
	len = (size_t)(row_end - row_start + 1) * ST7305_PAGE_BYTES;
	spi_write_blocking(st7305->config.spi,
			   &st7305->fb[row_start * ST7305_PAGE_BYTES], len);

	st7305_cs_deselect(st7305);
}

void st7305_flush(struct st7305 *st7305)
{
	st7305_flush_rows(st7305, 0, ST7305_HEIGHT - 1);
	st7305->dirty = false;
}

void st7305_flush_dirty(struct st7305 *st7305)
{
	if (!st7305->dirty)
		return;

	st7305_flush_rows(st7305, st7305->dirty_y0, st7305->dirty_y1);
	st7305->dirty = false;
}
