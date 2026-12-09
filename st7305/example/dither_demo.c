/* SPDX-License-Identifier: MIT */

#include <string.h>

#include "pico/stdlib.h"
#include "st7305.h"

#define FRAME_HOLD_MS	7000

extern const uint8_t dither_bayer_frame[ST7305_FB_SIZE];
extern const uint8_t dither_blue_noise_frame[ST7305_FB_SIZE];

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

/* The packed source uses the logical width, while panel RAM stays 300x400. */
static void draw_rotated_frame(const uint8_t *frame)
{
	int width = st7305_width(&st7305);
	int height = st7305_height(&st7305);
	int page_bytes = width / 4;

	st7305_clear(&st7305, false);
	for (int y = 0; y < height; y++) {
		const uint8_t *page = frame + (y / 2) * page_bytes;

		for (int x = 0; x < width; x++) {
			unsigned int bit = 7 - (2 * (x % 4) + y % 2);

			if (page[x / 4] & (1u << bit))
				st7305_draw_pixel(&st7305, x, y, true);
		}
	}
}

static void show_frame(const uint8_t *frame)
{
	if (config.rotation == ST7305_ROTATION_0)
		memcpy(st7305_framebuffer(&st7305), frame, ST7305_FB_SIZE);
	else
		draw_rotated_frame(frame);
	st7305_wait_te(&st7305, 100000);
	st7305_flush(&st7305);
	sleep_ms(FRAME_HOLD_MS);
}

int main(void)
{
	stdio_init_all();
	st7305_init(&st7305, &config);

	for (;;) {
		show_frame(dither_bayer_frame);
		show_frame(dither_blue_noise_frame);
	}
}
