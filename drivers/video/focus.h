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
#include <stdbool.h>

#define FOCUS_REGISTER_COUNT 0xC4

// These calculate all registers of the encoder. The caller has to free them.
// Returns if the mode is possible. Without a mode, there are no registers.
bool focus_calc_mode(const xbox_video_mode* mode, struct riva_regs* riva_out);
bool focus_calc_hdtv_mode(xbox_hdtv_mode hdtv_mode, void** encoder_regs);

#endif
