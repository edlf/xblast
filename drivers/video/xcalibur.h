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

// Registers of the encoder, 32 bits each. There is no public datasheet, so the names are ours. What they do is from the OXOS
// project (https://github.com/kooscode/oxos), that looked at how the retail BIOS uses them. A register that isn't here is
// unknown. 0x5A, 0x5B and 0x80 change with the size of the picture, so they could be for the clock.
#define XCALIBUR_OUTPUT          0x00 // Bit 1 turns it on
#define XCALIBUR_TV_STANDARD     0x01 // Guessed: it changes with PAL or NTSC, the number of lines, and composite or component
#define XCALIBUR_DACS            0x04 // The lowest 4 bits turn each one off
#define XCALIBUR_WSS             0x07 // The aspect ratio signal
#define XCALIBUR_CAPTION_CONTROL 0x09 // Closed captions
#define XCALIBUR_CAPTION_DATA    0x0A
#define XCALIBUR_CAPTION_WRITE   0x0B // Which field and byte the data is for
#define XCALIBUR_CAPTION_STATUS  0x14

// There are more registers behind these three. The only known ones are for copy protection: 0x0F turns it on.
#define XCALIBUR_EXTRA_REGISTER 0x0C
#define XCALIBUR_EXTRA_VALUE    0x0D
#define XCALIBUR_EXTRA_WRITE    0x0E // 1 writes the value

#define XCALIBUR_HDTV 0x1B // Guessed: 0 for SDTV, and different for 480p, 720p and 1080i

// Filters. The coefficients come right after the first register, that one probably controls the filter. It's unknown what each
// filter is for.
#define XCALIBUR_FILTER_1 0x1F // 16 registers with coefficients
#define XCALIBUR_FILTER_2 0x30 // 8
#define XCALIBUR_FILTER_3 0x39 // 8
#define XCALIBUR_FILTER_4 0x42 // 2
#define XCALIBUR_FILTER_5 0x45 // 3

// The size of the picture for the TV, and of the one from the GPU
#define XCALIBUR_OUTPUT_TOTALS        0x50 // Pixels per line in the upper half, lines in the lower one. Bit 15 is for interlaced.
#define XCALIBUR_OUTPUT_ACTIVE_LINES  0x51 // From bit 20, below that is the distance to the sync signal
#define XCALIBUR_OUTPUT_ACTIVE_PIXELS 0x52 // Same
#define XCALIBUR_INPUT_TOTALS         0x54
#define XCALIBUR_INPUT_ACTIVE_LINES   0x55
#define XCALIBUR_INPUT_ACTIVE_PIXELS  0x56

#define XCALIBUR_BLACK_COLOR    0x58 // Guessed: it has black in YUV, and the retail BIOS uses 0 for RGB
#define XCALIBUR_FLICKER_FILTER 0x60 // 7 registers

// These give all registers of the encoder, 32 bits each. The caller has to free them.
// Returns if the mode is possible. Without a mode, there are no registers.
bool xcalibur_calc_mode(const xbox_video_mode* mode, struct riva_regs* riva_out);
bool xcalibur_calc_hdtv_mode(xbox_hdtv_mode hdtv_mode, void** encoder_regs);

#endif
