/* SPDX-License-Identifier: MIT */
/*
 * ST7305 4.2" reflective LCD example / FPS benchmark
 *
 * Panel: W420HC018MONO-12Z (300 x 400, 1 bpp, ST7305, 4-wire SPI)
 *
 * Wiring:
 *   SCL -> GPIO18 (SPI0 SCK)   SDA -> GPIO19 (SPI0 TX)
 *   CS  -> GPIO13              DC  -> GPIO14
 *   RES -> GPIO15              TE  -> GPIO12
 *
 * Copyright (C) 2025-2026 Zheng Hua <hua.zheng@embeddedboys.com>
 */

#include <stdio.h>

#include "pico/stdlib.h"
#include "pico/stdio_usb.h"
#include "hardware/gpio.h"
#include "hardware/spi.h"

#include "st7305.h"

#define ARRAY_SIZE(a)	(sizeof(a) / sizeof((a)[0]))

/* Keep the driver instance static: it contains the 15000-byte framebuffer. */
static struct st7305 st7305;

static const struct st7305_config config = {
	.spi = spi_default,
	.sck_pin = PICO_DEFAULT_SPI_SCK_PIN,
	.mosi_pin = PICO_DEFAULT_SPI_TX_PIN,
	.cs_pin = 13,
	.dc_pin = 14,
	.res_pin = 15,
	.te_pin = 12,
	.baudrate = 30000000,
	.rotation = ST7305_ROTATION,
};

/* ========== demo drawing ========== */

#define DEMO_BAR_X		20
#define DEMO_BAR_BOTTOM		56
#define DEMO_BAR_HEIGHT		34

/* Stripe widths used by the test card, in pixels. */
static const uint8_t demo_widths[] = {1, 2, 3, 4, 6, 8};

static int demo_bar_width;

static void demo_draw_progress(uint8_t percent)
{
	int bar_y = st7305_height(&st7305) - DEMO_BAR_BOTTOM - DEMO_BAR_HEIGHT;
	int inner_width = st7305_width(&st7305) - 2 * DEMO_BAR_X - 4;
	int width;

	if (percent > 100)
		percent = 100;

	width = inner_width * percent / 100;

	if (width < demo_bar_width) {
		/* wrap-around: repaint the whole bar */
		st7305_fill_rect(&st7305, DEMO_BAR_X + 2, bar_y + 2,
				 inner_width, DEMO_BAR_HEIGHT - 4,
				 false);
		st7305_fill_rect(&st7305, DEMO_BAR_X + 2, bar_y + 2,
				 width, DEMO_BAR_HEIGHT - 4, true);
	} else if (width > demo_bar_width) {
		/* only the newly grown segment */
		st7305_fill_rect(&st7305, DEMO_BAR_X + 2 + demo_bar_width,
				 bar_y + 2, width - demo_bar_width,
				 DEMO_BAR_HEIGHT - 4, true);
	}

	demo_bar_width = width;
}

static void demo_draw_test_card(void)
{
	int width = st7305_width(&st7305);
	int height = st7305_height(&st7305);
	int left = 20, top = 20;
	int patch_width = width / 2 - 30;
	int patch_height = (height - 160) / 2;
	int right = width / 2 + 10, bottom = top + patch_height + 20;
	int stripe_width = patch_width / (int)ARRAY_SIZE(demo_widths);
	int stripe_height = patch_height / (int)ARRAY_SIZE(demo_widths);
	int bar_y = height - DEMO_BAR_BOTTOM - DEMO_BAR_HEIGHT;
	int i, x, y;

	st7305_clear(&st7305, false); /* white background */

	/* double border */
	st7305_draw_frame(&st7305, 0, 0, width, height, true);
	st7305_draw_frame(&st7305, 4, 4, width - 8, height - 8, true);

	/* checkerboard, 10x10 px cells */
	for (y = 0; y < patch_height; y++)
		for (x = 0; x < patch_width; x++)
			if (((x / 10) + (y / 10)) & 1)
				st7305_draw_pixel(&st7305, left + x, top + y,
						  true);

	/* vertical stripes */
	for (i = 0; i < (int)ARRAY_SIZE(demo_widths); i++) {
		int thickness = demo_widths[i];
		int stripe_x = right + i * stripe_width;
		int dx, k;

		for (dx = 0; dx + thickness <= stripe_width; dx += 2 * thickness)
			for (k = 0; k < thickness; k++)
				st7305_draw_line(&st7305,
						 stripe_x + dx + k, top,
						 stripe_x + dx + k,
						 top + patch_height - 1, true);
	}

	/* horizontal stripes */
	for (i = 0; i < (int)ARRAY_SIZE(demo_widths); i++) {
		int thickness = demo_widths[i];
		int stripe_y = bottom + i * stripe_height;
		int dy, k;

		for (dy = 0; dy + thickness <= stripe_height; dy += 2 * thickness)
			for (k = 0; k < thickness; k++)
				st7305_draw_line(&st7305, left,
						 stripe_y + dy + k,
						 left + patch_width - 1,
						 stripe_y + dy + k, true);
	}

	/* cross-hatch */
	for (y = 0; y < patch_height; y++)
		for (x = 0; x < patch_width; x++)
			if (((x + y) % 16) < 2 ||
			    ((x - y + (patch_height + 15) / 16 * 16 + 8) % 16) < 2)
				st7305_draw_pixel(&st7305, right + x,
						  bottom + y, true);

	/* progress bar frame */
	st7305_draw_frame(&st7305, DEMO_BAR_X, bar_y,
			  width - 2 * DEMO_BAR_X, DEMO_BAR_HEIGHT, true);
	demo_bar_width = 0;
}

/* ========== main ========== */

int main(void)
{
	uint32_t card_us, full_us, panel_hz, t0;
	uint32_t last_render_us = 0, last_flush_us = 0;
	uint32_t last_stats, frames = 0, te_timeouts = 0;
	uint32_t render_start, flush_start, pipeline_us, te_hz, now;
	uint8_t percent = 0;

	stdio_init_all();

	st7305_init(&st7305, &config);

	t0 = time_us_32();
	demo_draw_test_card();
	card_us = time_us_32() - t0;

	t0 = time_us_32();
	st7305_flush(&st7305);
	full_us = time_us_32() - t0;

	/* Measure the panel's own refresh rate from TE. */
	st7305_te_reset(&st7305);
	sleep_ms(1000);
	panel_hz = st7305_te_take_count(&st7305);

	if (stdio_usb_connected()) {
		printf("ST7305 W420: %dx%d, rotation %u, fb %d bytes, SPI req %lu Hz, actual %u Hz\n",
		       st7305_width(&st7305), st7305_height(&st7305),
		       (unsigned int)config.rotation, ST7305_FB_SIZE,
		       (unsigned long)config.baudrate,
		       (unsigned)spi_get_baudrate(config.spi));
		printf("bench: card render %lu us, full flush %lu us (%lu fps), TE %lu Hz\n",
		       (unsigned long)card_us, (unsigned long)full_us,
		       (unsigned long)(full_us ? 1000000u / full_us : 0),
		       (unsigned long)panel_hz);
	}

	last_stats = time_us_32();

	for (;;) {
		if (!st7305_wait_te(&st7305, 100000))
			te_timeouts++;

		render_start = time_us_32();
		percent++;
		if (percent > 100)
			percent = 0;
		demo_draw_progress(percent);
		last_render_us = time_us_32() - render_start;

		flush_start = time_us_32();
		st7305_flush_dirty(&st7305);
		last_flush_us = time_us_32() - flush_start;
		frames++;

		if (time_us_32() - last_stats >= 1000000) {
			now = time_us_32();
			pipeline_us = last_render_us + last_flush_us;
			te_hz = st7305_te_take_count(&st7305);

			if (stdio_usb_connected())
				printf("fps: loop %lu, pipeline %lu (render %lu us, flush %lu us), TE %lu Hz, timeouts %lu\n",
				       (unsigned long)frames,
				       (unsigned long)(pipeline_us ?
						       1000000u / pipeline_us : 0),
				       (unsigned long)last_render_us,
				       (unsigned long)last_flush_us,
				       (unsigned long)te_hz,
				       (unsigned long)te_timeouts);

			frames = 0;
			te_timeouts = 0;
			last_stats = now;
		}
	}
}
