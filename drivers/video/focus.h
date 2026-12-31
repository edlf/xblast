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

#define FOCUS_REGISTER_COUNT 0xC4

// Registers of the encoder. The names in capitals are the ones of the FS453/4 datasheet (hardware reference, table 5). The ones
// that are bigger than 8 bits start with the lowest byte. A register that is only a number in our code isn't in that table, and
// the Linux drivers for this chip don't have a name for it either.
#define FOCUS_INPUT_WIDTH      0x04 // IHW
#define FOCUS_VERTICAL_SCALE   0x06 // VSC
#define FOCUS_SHRINK           0x08 // Lower half of HSC, horizontally
#define FOCUS_ENLARGE          0x09 // Upper half
#define FOCUS_BYPASS           0x0A // Of the bridge
#define FOCUS_COMMAND          0x0C // CR
#define FOCUS_MISC             0x0E // MISC, the input interface
#define FOCUS_NCO_NUMERATOR    0x10 // NCON
#define FOCUS_NCO_DENOMINATOR  0x14 // NCOD
#define FOCUS_PLL_M            0x18 // And the pump control in the upper half
#define FOCUS_PLL_N            0x1A
#define FOCUS_PLL_P            0x1C // Post-divider, one in each byte
#define FOCUS_FLICKER_FILTER   0x26 // FLK
#define FOCUS_GPIO             0x28
#define FOCUS_ID               0x32
#define FOCUS_STATUS           0x34
#define FOCUS_FIFO_LATENCY     0x38 // FIFO_LAT
#define FOCUS_CHROMA_FREQUENCY 0x40 // CHR_FREQ
#define FOCUS_MISC_45          0x45
#define FOCUS_MISC_46          0x46
#define FOCUS_HSYNC_WIDTH      0x48 // HSYNC_WID
#define FOCUS_BURST_WIDTH      0x49 // BURST_WID
#define FOCUS_BACK_PORCH       0x4A // BPORCH
#define FOCUS_BURST_CB         0x4B // CB_BURST
#define FOCUS_BURST_CR         0x4C // CR_BURST
#define FOCUS_MISC_4D          0x4D
#define FOCUS_BLACK_LEVEL      0x4E // BLACK_LVL
#define FOCUS_BLANK_LEVEL      0x50 // BLANK_LVL
#define FOCUS_LINE_COUNT       0x57 // NUM_LINES
#define FOCUS_WHITE_LEVEL      0x5E // WHITE_LVL
#define FOCUS_GAIN_CB          0x60 // CB_GAIN
#define FOCUS_GAIN_CR          0x62 // CR_GAIN
#define FOCUS_BREEZEWAY        0x69 // BR_WAY
#define FOCUS_FRONT_PORCH      0x6C // FR_PORCH
#define FOCUS_PIXEL_COUNT      0x71 // NUM_PIXELS
#define FOCUS_FIRST_LINE       0x73 // 1ST_LINE
#define FOCUS_MISC_74          0x74
#define FOCUS_SYNC_LEVEL       0x75 // SYNC_LVL
#define FOCUS_VBI_BLANK_LEVEL  0x7C // VBI_BL_LVL, outside of the picture
#define FOCUS_VERSION          0x7F // ENC_VER
#define FOCUS_WSS_CONFIG       0x80 // WSS is the aspect ratio signal
#define FOCUS_WSS_CLOCK        0x81 // WSS_CLK
#define FOCUS_WSS_DATA_1       0x83 // WSS_DATAF1, for one field
#define FOCUS_WSS_DATA_0       0x86 // WSS_DATAF0, for the other one
#define FOCUS_WSS_LINE_1       0x89 // WSS_LNF1
#define FOCUS_WSS_LINE_0       0x8A // WSS_LNF0
#define FOCUS_WSS_LEVEL        0x8B // WSS_LVL
#define FOCUS_VIDEO_CONTROL    0x92 // VID_CNTL0
#define FOCUS_HD_SYNC_PORCH    0x94 // HD_FP_SYNC, the sync width and the front porch
#define FOCUS_HD_PORCH_OFFSET  0x96 // HD_YOFF_BP, the back porch and the luma offset
#define FOCUS_HD_SYNC_DELAY    0x98 // SYNC_DL
#define FOCUS_DAC_CONTROL      0x9E // DAC_CNTL
#define FOCUS_POWER            0xA0 // PWR_MGNT, also turns on the clocks
#define FOCUS_MATRIX_RED       0xA2 // RED_MTX, for RGB to YUV
#define FOCUS_MATRIX_GREEN     0xA4 // GRN_MTX
#define FOCUS_MATRIX_BLUE      0xA6 // BLU_MTX
#define FOCUS_SCALE_RED        0xA8 // RED_SCL, 0x100 is the original value
#define FOCUS_SCALE_GREEN      0xAA // GRN_SCL
#define FOCUS_SCALE_BLUE       0xAC // BLU_SCL
#define FOCUS_CAPTION_CONTROL  0xB2 // Closed captions
#define FOCUS_CAPTION_BLANKING 0xB6
#define FOCUS_HD_FIRST_PIXEL   0xB8 // HACT_ST
#define FOCUS_HD_WIDTH         0xBA // HACT_WD
#define FOCUS_HD_FIRST_LINE    0xBC // VACT_ST
#define FOCUS_HD_HEIGHT        0xBE // VACT_HT
#define FOCUS_LUMA_BANDWIDTH   0xC2

#ifndef __ASSEMBLER__

#include "encoder.h"
#include <stdbool.h>

// These calculate all registers of the encoder. The caller has to free them.
// Returns if the mode is possible. Without a mode, there are no registers.
bool focus_calc_mode(const xbox_video_mode* mode, struct riva_regs* riva_out);
bool focus_calc_hdtv_mode(xbox_hdtv_mode hdtv_mode, void** encoder_regs);

#endif // __ASSEMBLER__

#endif
