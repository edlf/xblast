// SPDX-License-Identifier: GPL-2.0-only

/*
 * linux/drivers/video/xbox/xcalibur.c - Xbox driver for Xcalibur encoder
 *
 * Maintainer: David Pye (dmp) <dmp@davidmpye.dyndns.org>
 *
 * Known bugs and issues:
 *
 * none
 */


#ifndef XCALIBUR_H_
#define XCALIBUR_H_

#include "encoder.h"
#include <stdbool.h>

#define XCALIBUR_REGISTER_COUNT 0x90

// These give all registers of the encoder, 32 bits each. The caller has to free them.
// Returns if the mode is possible. Without a mode, there are no registers.
bool xcalibur_calc_mode(const xbox_video_mode* mode, struct riva_regs* riva_out);
bool xcalibur_calc_hdtv_mode(xbox_hdtv_mode hdtv_mode, void** encoder_regs);

#endif
