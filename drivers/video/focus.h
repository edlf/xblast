// SPDX-License-Identifier: GPL-2.0-only

/*
 * linux/drivers/video/riva/focus.c - Xbox driver for Focus encoder
 *
 * Maintainer: David Pye (dmp) <dmp@davidmpye.dyndns.org>
 *
 * Known bugs and issues:
 *
 * none
 */


#ifndef focus_h_
#define focus_h_

#include "encoder.h"

int focus_calc_mode(xbox_video_mode* mode, struct riva_regs* riva_out);
int focus_calc_hdtv_mode(xbox_hdtv_mode hdtv_mode, uint8_t pll_int, void** encoder_regs);

#endif
