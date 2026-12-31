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

// Registers of the encoder, only the even ones exist. The names in capitals are the ones of the CX25870/871 datasheet.
// The ones that are bigger than 8 bits start with the lowest byte.
#define CONEXANT_FIRST_REGISTER           0x2E
#define CONEXANT_HDTV                     0x2E // And the sync signals of the outputs
#define CONEXANT_INPUT_OPTIONS            0x32 // DRVS, CSC_SEL, and a bit of CONEXANT_INPUT_MODE
#define CONEXANT_HIGHEST_BITS             0x38 // Of many others, and EN_32CLK
#define CONEXANT_INPUT_GAIN_Y             0x3C // MCOMPY. 0x80 is the original value, also for the next two.
#define CONEXANT_INPUT_GAIN_U             0x3E // MCOMPU
#define CONEXANT_INPUT_GAIN_V             0x40 // MCOMPV
#define CONEXANT_BRIGHTNESS               0x5A // Y_OFF
#define CONEXANT_WSS_CLOCK                0x66 // Up to 0x6A, for the widescreen signaling
#define CONEXANT_RESET                    0x6C // And FLD_MODE, EACTIVE, EN_REG_RD and EN_SCART
#define CONEXANT_OUTPUT_CLOCKS            0x76 // H_CLKO
#define CONEXANT_OUTPUT_ACTIVE_CLOCKS     0x78 // H_ACTIVE
#define CONEXANT_HSYNC_WIDTH              0x7A
#define CONEXANT_BURST_START              0x7C
#define CONEXANT_BURST_END                0x7E // The hardware adds 128
#define CONEXANT_OUTPUT_LINE_BLANK        0x80 // H_BLANKO
#define CONEXANT_OUTPUT_FIELD_BLANK       0x82 // V_BLANKO
#define CONEXANT_OUTPUT_ACTIVE_LINES      0x84 // V_ACTIVEO
#define CONEXANT_OUTPUT_HIGH_BITS         0x86 // Of H_CLKO, H_ACTIVE and V_ACTIVEO
#define CONEXANT_INPUT_CLOCKS             0x8A // H_CLKI
#define CONEXANT_INPUT_LINE_BLANK         0x8C // H_BLANKI
#define CONEXANT_INPUT_CLOCKS_HIGH_BITS   0x8E // Of H_CLKI and H_BLANKI
#define CONEXANT_INPUT_LINES              0x90 // V_LINESI
#define CONEXANT_INPUT_FIELD_BLANK        0x92 // V_BLANKI
#define CONEXANT_INPUT_ACTIVE_LINES       0x94 // V_ACTIVEI
#define CONEXANT_INPUT_LINES_HIGH_BITS    0x96 // Of V_LINESI and V_ACTIVEI
#define CONEXANT_VERTICAL_SCALE           0x98 // V_SCALE
#define CONEXANT_VERTICAL_SCALE_HIGH_BITS 0x9A // And of H_BLANKO
#define CONEXANT_PLL_FRACTION             0x9C // PLL_FRACT, also 0x9E
#define CONEXANT_PLL                      0xA0 // PLL_INT
#define CONEXANT_TV_STANDARD              0xA2
#define CONEXANT_SYNC_LEVEL               0xA4 // SYNC_AMP
#define CONEXANT_BURST_LEVEL              0xA6 // BST_AMP
#define CONEXANT_LEVELS                   0xA8 // Of the output, also 0xAA and 0xAC. The picture is black when they are 0.
#define CONEXANT_SUBCARRIER               0xAE // Up to 0xB4, the frequency of the color signal
#define CONEXANT_AUTOCONFIG               0xB8
#define CONEXANT_DACS                     0xBA // Turns each one off, and SLAVER
#define CONEXANT_OUTPUT                   0xC4
#define CONEXANT_INPUT_MODE               0xC6 // IN_MODE
#define CONEXANT_OUTPUT_ROUTING           0xCE // What each of the four DACs puts out
#define CONEXANT_OUTPUT_MODE              0xD6 // OUT_MODE

#ifndef __ASSEMBLER__

#include "encoder.h"
#include <stdbool.h>

// These calculate the registers of the encoder, from CONEXANT_FIRST_REGISTER. The caller has to free them.
// Returns if the mode is possible. Without a mode, there are no registers.
bool conexant_calc_mode(const xbox_video_mode* mode, struct riva_regs* riva_out);
bool conexant_calc_vga_mode(xbox_av_type av_type, uint8_t pll_int, void** reg_ptr);
bool conexant_calc_hdtv_mode(xbox_hdtv_mode hdtv_mode, uint8_t pll_int, void** reg_ptr);

#endif // __ASSEMBLER__

#endif
