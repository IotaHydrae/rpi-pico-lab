/* SPDX-License-Identifier: MIT */
/*
 * ST7305 driver for the W420HC018MONO-12Z 4.2" reflective mono LCD
 *
 * Panel:  300 x 400, 1 bpp, 4-wire write-only SPI
 * Driver: Sitronix ST7305
 *
 * Display RAM layout (ST7305 datasheet v0.2, sections 7.2.2 / 7.2.3):
 *   - one addressable window row is a pair of gate lines;
 *   - one byte holds 4 adjacent pixels of the even gate line in bits
 *     7/5/3/1 and the same 4 pixels of the odd gate line in bits 6/4/2/0;
 *   - 75 bytes per row pair, 200 row pairs, 15000 bytes per frame;
 *   - window CASET 0x12..0x2A, RASET 0x00..0xC7;
 *   - with display inversion off (0x20) a set RAM bit is black.
 *
 * Copyright (C) 2025-2026 Zheng Hua <hua.zheng@embeddedboys.com>
 */

#ifndef ST7305_H
#define ST7305_H

#include <stdbool.h>
#include <stdint.h>

#include "hardware/spi.h"

#define ST7305_WIDTH		300	/* pixels per gate line */
#define ST7305_HEIGHT		400	/* gate lines */
#define ST7305_PAGE_BYTES	(ST7305_WIDTH / 4)	/* 75 bytes / 2 lines */
#define ST7305_PAGES		(ST7305_HEIGHT / 2)	/* 200 */
#define ST7305_FB_SIZE		(ST7305_PAGE_BYTES * ST7305_PAGES)

/* Counterclockwise rotation of the image on the native panel. */
enum st7305_rotation {
	ST7305_ROTATION_0 = 0,
	ST7305_ROTATION_90 = 90,
	ST7305_ROTATION_180 = 180,
	ST7305_ROTATION_270 = 270,
};

struct st7305_config {
	spi_inst_t *spi;
	uint8_t sck_pin;
	uint8_t mosi_pin;
	uint8_t cs_pin;
	uint8_t dc_pin;
	uint8_t res_pin;
	uint8_t te_pin;		/* TE input, syncs RAM writes to the panel */
	uint32_t baudrate;
	enum st7305_rotation rotation;
};

struct st7305 {
	struct st7305_config config;
	uint8_t fb[ST7305_FB_SIZE];
	int dirty_y0;
	int dirty_y1;
	bool dirty;
	volatile uint32_t te_frames;
};

/**
 * st7305_init - initialize the panel
 * @st7305: driver instance
 * @config: SPI, pin and baudrate configuration
 *
 * Initializes SPI and GPIOs, registers the TE interrupt, runs the W420
 * init sequence and clears the panel to white.  The instance contains the
 * 15000-byte framebuffer and must be static or global; do not put it on
 * the stack.
 */
void st7305_init(struct st7305 *st7305,
		 const struct st7305_config *config);

void st7305_reset(struct st7305 *st7305);
void st7305_display_on(struct st7305 *st7305);
void st7305_display_off(struct st7305 *st7305);
void st7305_sleep(struct st7305 *st7305, bool enable);
void st7305_set_inversion(struct st7305 *st7305, bool on);

/* Logical dimensions and drawing coordinates follow config.rotation. */
int st7305_width(const struct st7305 *st7305);
int st7305_height(const struct st7305 *st7305);

/* Drawing: black = true, white = false. */
void st7305_clear(struct st7305 *st7305, bool black);
void st7305_draw_pixel(struct st7305 *st7305, int x, int y, bool black);
void st7305_fill_rect(struct st7305 *st7305, int x, int y, int w, int h,
		      bool black);
void st7305_draw_line(struct st7305 *st7305, int x0, int y0, int x1, int y1,
		      bool black);
void st7305_draw_frame(struct st7305 *st7305, int x, int y, int w, int h,
		       bool black);

void st7305_flush(struct st7305 *st7305);
void st7305_flush_dirty(struct st7305 *st7305);

/*
 * The Pico SDK installs a single global GPIO IRQ callback, so only one
 * instance may use TE, and other code must not install the same callback.
 * The TE pin is configured as an input with a pull-down; if TE is not
 * connected, st7305_wait_te() times out.
 */
uint32_t st7305_te_count(const struct st7305 *st7305);
uint32_t st7305_te_take_count(struct st7305 *st7305);
void st7305_te_reset(struct st7305 *st7305);

/**
 * st7305_wait_te - wait for the next TE edge
 * @st7305: driver instance
 * @timeout_us: timeout in microseconds
 *
 * Uses WFE while waiting.  Returns true if an edge was seen, false on
 * timeout.
 */
bool st7305_wait_te(struct st7305 *st7305, uint32_t timeout_us);

/* Direct access to the framebuffer in native, unrotated ST7305 RAM layout. */
uint8_t *st7305_framebuffer(struct st7305 *st7305);

#endif /* ST7305_H */
