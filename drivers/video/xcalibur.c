/*
 * linux/drivers/video/xbox/xcalibur.c - Xbox driver for Xcalibur encoder
 *
 * Maintainer: David Pye (dmp) <dmp@davidmpye.dyndns.org>
 *
 * This file is subject to the terms and conditions of the GNU General Public
 * License.  See the file COPYING in the main directory of this archive
 * for more details.
 *
 * Known bugs and issues:
 * Overscanned composite and svideo, 480p and 720p component only.
 *
 */
#include "xcalibur.h"
#include "encoder.h"
#include "string.h"
#include "xcalibur-regs.h"

typedef struct {
    unsigned char reg;
    unsigned int  value;
} xcal_reg_value;

/* Differences to HDTV_XCal_Vals_480p, which is for a 640 pixels wide picture.
 * There is no public datasheet for this chip, these are retail BIOS values as documented
 * by the OXOS project (https://github.com/kooscode/oxos, GPLv2).
 * Known fields: 0x50/0x54 = totals, 0x51/0x55 = active lines, 0x52/0x56 = active pixels */
static const xcal_reg_value xcal_480p_720wide[] = {
    {0x01, 0x00490030},
    {0x31, 0x0010FFFB}, // The table has these four filter values with the sign cut off
    {0x38, 0xFFFB0010},
    {0x3A, 0x000EFFFC},
    {0x41, 0xFFFC000E},
    {0x50, 0x035A020D},
    {0x52, 0x2D000020},
    {0x54, 0x035A020D},
    {0x56, 0x2D000060},
    {0x5A, 0x0000004E},
    {0x80, 0x00000006},
};

static const xcal_reg_value xcal_720p[] = {
    {0x1B, 0x01000001},
    {0x31, 0x00000000},
    {0x32, 0x011A0000},
    {0x33, 0x00000000},
    {0x34, 0x00000000},
    {0x35, 0x00000000},
    {0x36, 0x011A0000},
    {0x37, 0x00000000},
    {0x38, 0x00000000},
    {0x3A, 0x00000000},
    {0x3B, 0x00F00000},
    {0x3C, 0x00000000},
    {0x3D, 0x00000000},
    {0x3E, 0x00000000},
    {0x3F, 0x00F00000},
    {0x40, 0x00000000},
    {0x41, 0x00000000},
    {0x42, 0x00000000},
    {0x45, 0x00000000},
    {0x50, 0x067202EE},
    {0x51, 0x2D00681A},
    {0x52, 0x501000D2},
    {0x54, 0x067202EE},
    {0x55, 0x2D00681A},
    {0x56, 0x50100104},
    {0x5A, 0x00000034},
    {0x5B, 0x002EE2EE},
    {0x61, 0x00000040},
    {0x62, 0x00000040},
    {0x63, 0x00000040},
    {0x64, 0x00000040},
    {0x65, 0x00000040},
    {0x66, 0x00000040},
    {0x80, 0x0000000B},
};

static void xcalibur_patch(unsigned int *regs, const xcal_reg_value *patch, unsigned int count) {
    unsigned int i;
    for (i = 0; i < count; i++) {
        regs[patch[i].reg] = __builtin_bswap32(patch[i].value); // Tables are stored byte swapped
    }
}

int xcalibur_calc_hdtv_mode(
    xbox_hdtv_mode hdtv_mode,
    int            dotClock,
    void         **regs) {
    *regs = (void *)malloc(0x90 * sizeof(char) * 4);
    memcpy(*regs, &HDTV_XCal_Vals_480p[0], 0x90 * sizeof(char) * 4);

    switch (hdtv_mode) {
    case HDTV_480p:
        xcalibur_patch(*regs, xcal_480p_720wide, sizeof(xcal_480p_720wide) / sizeof(xcal_480p_720wide[0]));
        return 1;
    case HDTV_720p:
        xcalibur_patch(*regs, xcal_720p, sizeof(xcal_720p) / sizeof(xcal_720p[0]));
        return 1;
    default:
        return 0; // No 1080i yet
    }
}

int xcalibur_calc_mode(xbox_video_mode *mode, struct riva_regs *riva_out) {
    // These registers consist of 4 bytes per address.
    riva_out->encoder_regs = (void *)malloc(0x90 * sizeof(char) * 4);

    // Syncs.
    switch (mode->tv_encoding) {
    case TV_ENC_PALBDGHI:
        memcpy(riva_out->encoder_regs, &Composite_XCal_Vals_PAL[0], 0x90 * sizeof(char) * 4);
        riva_out->ext.vsyncstart = 481;
        riva_out->ext.hsyncstart = 703;
        riva_out->ext.htotal     = 800 - 1;
        riva_out->ext.vtotal     = 520 - 1;
        break;

    case TV_ENC_NTSC:
    default: // Default to NTSC
        memcpy(riva_out->encoder_regs, &Composite_XCal_Vals_NTSC[0], 0x90 * sizeof(char) * 4);
        riva_out->ext.vsyncstart = 487;
        riva_out->ext.hsyncstart = 683;
        riva_out->ext.htotal     = 780 - 1;
        riva_out->ext.vtotal     = 525 - 1;
        break;
    }

    riva_out->ext.width        = mode->xres;
    riva_out->ext.height       = mode->yres;
    riva_out->ext.vcrtc        = mode->yres - 1;
    riva_out->ext.vend         = mode->yres - 1;
    riva_out->ext.vsyncend     = riva_out->ext.vsyncstart + 3;
    riva_out->ext.vvalidstart  = 0;
    riva_out->ext.vvalidend    = mode->yres - 1;
    riva_out->ext.hend         = mode->xres + 7;
    riva_out->ext.hcrtc        = mode->xres - 1;
    riva_out->ext.hsyncend     = riva_out->ext.hsyncstart + 32;
    riva_out->ext.hvalidstart  = 0;
    riva_out->ext.hvalidend    = mode->xres - 1;
    riva_out->ext.crtchdispend = mode->xres;
    riva_out->ext.crtcvstart   = mode->yres + 32;
    // increased from 32
    riva_out->ext.crtcvtotal   = mode->yres + 64;

    return 1;
}
