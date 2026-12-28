// SPDX-License-Identifier: GPL-2.0-only

/*
 * linux/drivers/video/riva/conexant.h - Xbox driver for conexant chip
 *
 * Maintainer: Oliver Schwartz <Oliver.Schwartz@gmx.de>
 *
 * Contributors:
 *
 * Known bugs and issues:
 *
 *      none
 */

#ifndef conexant_h
#define conexant_h

#include "encoder.h"
#include <stdbool.h>

// These calculate the registers of the encoder, from 0x2E. The caller has to free them.
// Returns if the mode is possible. Without a mode, there are no registers.
bool conexant_calc_mode(const xbox_video_mode* mode, struct riva_regs* riva_out);
bool conexant_calc_vga_mode(xbox_av_type av_type, uint8_t pll_int, void** reg_ptr);
bool conexant_calc_hdtv_mode(xbox_hdtv_mode hdtv_mode, uint8_t pll_int, void** reg_ptr);

#endif
