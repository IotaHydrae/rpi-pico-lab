/* SPDX-License-Identifier: MIT */

	.section .rodata.dither_images,"a",%progbits
	.balign 4
	.global dither_bayer_frame
	.type dither_bayer_frame, %object
dither_bayer_frame:
	.incbin DITHER_BAYER_IMAGE
	.size dither_bayer_frame, . - dither_bayer_frame
	.if . - dither_bayer_frame != 15000
	.error "Bayer image must be one 15000-byte W420 frame"
	.endif

	.balign 4
	.global dither_blue_noise_frame
	.type dither_blue_noise_frame, %object
dither_blue_noise_frame:
	.incbin DITHER_BLUE_NOISE_IMAGE
	.size dither_blue_noise_frame, . - dither_blue_noise_frame
	.if . - dither_blue_noise_frame != 15000
	.error "Blue-noise image must be one 15000-byte W420 frame"
	.endif
