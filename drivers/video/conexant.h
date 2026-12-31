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

// Registers of the encoder, only the even ones exist. The names in capitals are the ones of the CX25870/871 datasheet
// (100381B, tables 2-1 and 2-5). The ones that are bigger than 8 bits start with the lowest byte.
#define CONEXANT_FIRST_REGISTER           0x2E
#define CONEXANT_HDTV                     0x2E // And the sync signals of the outputs
#define CONEXANT_INPUT_OPTIONS            0x32 // DRVS, CSC_SEL and IN_MODE[3]
#define CONEXANT_HIGHEST_BITS             0x38 // Of many others, and PLL_32CLK
#define CONEXANT_OUTPUT_GAIN_Y            0x3C // MCOMPY, for component video. 0x80 is the original value, also for the next two.
#define CONEXANT_OUTPUT_GAIN_U            0x3E // MCOMPU
#define CONEXANT_OUTPUT_GAIN_V            0x40 // MCOMPV
#define CONEXANT_BRIGHTNESS               0x5A // Y_OFF
#define CONEXANT_WSS_CLOCK                0x66 // WSSINC, up to 0x6A. For the widescreen signaling.
#define CONEXANT_TIMING_RESET             0x6C // TIMING_RST, and FLD_MODE, EACTIVE, EN_SCART and EN_REG_RD
#define CONEXANT_OUTPUT_CLOCKS            0x76 // H_CLKO
#define CONEXANT_ACTIVE_PIXELS            0x78 // H_ACTIVE, for the input and the output
#define CONEXANT_HSYNC_WIDTH              0x7A
#define CONEXANT_BURST_START              0x7C // HBURST_BEGIN
#define CONEXANT_BURST_END                0x7E // HBURST_END. The hardware adds 128.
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
#define CONEXANT_TV_STANDARD              0xA2 // PAL_MD, 625LINE, VSYNC_DUR and SETUP
#define CONEXANT_SYNC_LEVEL               0xA4 // SYNC_AMP
#define CONEXANT_BURST_LEVEL              0xA6 // BST_AMP
#define CONEXANT_LEVEL_CR                 0xA8 // MCR. The picture is black when this and the next two are 0.
#define CONEXANT_LEVEL_CB                 0xAA // MCB
#define CONEXANT_LEVEL_Y                  0xAC // MY
#define CONEXANT_SUBCARRIER               0xAE // MSC, up to 0xB4. The frequency of the color signal.
#define CONEXANT_AUTOCONFIG               0xB8 // CONFIG. Writing to it changes 0x38, and 0x76 up to 0xB4.
#define CONEXANT_DACS                     0xBA // Turns each one off, and SLAVER
#define CONEXANT_OUTPUT                   0xC4 // EN_OUT, and the closed captions
#define CONEXANT_INPUT_MODE               0xC6 // IN_MODE
#define CONEXANT_OUTPUT_ROUTING           0xCE // OUT_MUXA to OUT_MUXD, what each of the four DACs puts out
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
