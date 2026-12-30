// SPDX-License-Identifier: GPL-2.0-only

/*
 * linux/drivers/video/riva/focus.c - Xbox driver for Focus encoder
 *
 * Maintainer: David Pye (dmp) <dmp@davidmpye.dyndns.org>
 *
 * Known bugs and issues:
 *
 * VGA SoG/internal sync not yet implemented
 */

#include "focus.h"
#include "string.h"
#include <stdlib.h>

typedef struct {
    uint8_t address;
    uint8_t value;
} Register;

// Every mode starts with these, the other tables only have what is different. Registers that aren't here are 0, or always
// calculated. Same as the retail BIOS (5838, 640x480 PAL), as documented by the OXOS project
// (https://github.com/kooscode/oxos, GPLv2), except for the position of the picture, the scaler and the commands
static const Register palRegisters[] = {
    // The input and the scaler. SDTV calculates the scaler.
    {0x04, 0x80},
    {0x05, 0x02},
    {0x06, 0xAA},
    {0x07, 0x0A},
    {0x09, 0x10},
    // Commands, and the input interface
    {0x0c, 0x03},
    {0x0d, 0x21},
    {0x0e, 0x15},
    {0x0f, 0x04},
    // Flicker filter
    {0x26, 0x10},
    // FIFO latency
    {0x38, 0xA4},
    // Chroma frequency: 4.43361875 MHz
    {0x40, 0x2A},
    {0x41, 0x09},
    {0x42, 0x8A},
    {0x43, 0xCB},
    {0x46, 0x8D}, // Miscellaneous
    // HSync width, burst width, back porch, burst amplitude
    {0x48, 0x7C},
    {0x49, 0x3C},
    {0x4a, 0x9A},
    {0x4b, 0x2F},
    {0x4c, 0x21},
    {0x4d, 0x01}, // Miscellaneous
    // Black, blank and white level
    {0x4e, 0x3F},
    {0x50, 0x3E},
    {0x51, 0x03},
    {0x5e, 0xC8},
    // Colour saturation
    {0x60, 0x9D},
    {0x62, 0x9D},
    // Breezeway, front porch, first line
    {0x69, 0x1A},
    {0x6c, 0x1E},
    {0x73, 0x15},
    {0x74, 0x49}, // Miscellaneous
    // Sync level, blank level outside of the picture
    {0x75, 0x10},
    {0x7c, 0x3E},
    {0x7d, 0x03},
    // WSS (aspect ratio signal): setup, 4:3 for both fields, lines, level
    {0x80, 0x57},
    {0x81, 0x2F},
    {0x82, 0x07},
    {0x85, 0x08},
    {0x88, 0x08},
    {0x89, 0x16},
    {0x8a, 0x16},
    {0x8b, 0x9C},
    {0x8c, 0x03},
    // YUV input, SVIDEO/COMPOSITE, YUV matrix bypass
    {0x92, 0xC4},
    {0x93, 0x48},
    {0x9b, 0x80},
    // DAC routing, SDTV clock
    {0x9e, 0xE4},
    {0xa1, 0x02},
    // Closed captions
    {0xb2, 0xD7},
    {0xb3, 0x05},
    {0xb6, 0xF0},
    // Luma bandwidth
    {0xc2, 0xEE},
    // The retail BIOS doesn't write these, they are from Cromwell
    {0x28, 0x0C},
    {0x29, 0x01},
    {0x2e, 0x08},
    {0x2f, 0x11},
    {0x31, 0x0F},
    {0x32, 0x05},
    {0x33, 0xFE},
    {0x34, 0x0B},
    {0x35, 0x80},
    {0x52, 0x17},
    {0x53, 0x21},
    {0x54, 0x1B},
    {0x55, 0x1B},
    {0x56, 0x24},
    {0x57, 0x9C},
    {0x58, 0x01},
    {0x59, 0x3E},
    {0x5a, 0x0F},
    {0x5b, 0x0F},
    {0x5c, 0x60},
    {0x5d, 0x05},
    {0x61, 0x04},
    {0x63, 0x01},
    {0x64, 0x02},
    {0x66, 0x0A},
    {0x67, 0x05},
    {0x6a, 0xFF},
    {0x6b, 0x03},
    {0x6d, 0x0F},
    {0x6e, 0x78},
    {0x71, 0xB1},
    {0x72, 0x04},
    {0x77, 0xA3},
    {0x78, 0xC8},
    {0x79, 0x15},
    {0x7a, 0x05},
    {0x7b, 0x15},
    {0x7f, 0x20},
};

// What NTSC needs on top of palRegisters, also from the retail BIOS (5838, 640x480 NTSC-M)
static const Register ntscRegisters[] = {
    {0x0d, 0x20},
    // Chroma frequency: 3.579545 MHz
    {0x40, 0x21},
    {0x41, 0xF0},
    {0x42, 0x7C},
    {0x43, 0x1F},
    {0x46, 0x89}, // Miscellaneous
    // Burst width, back porch, burst amplitude
    {0x49, 0x40},
    {0x4a, 0x80},
    {0x4b, 0x3E},
    {0x4c, 0x00},
    // Black and blank level
    {0x4e, 0x46},
    {0x4f, 0x02},
    {0x50, 0x3C},
    {0x51, 0x00},
    // Number of lines: 525. The retail BIOS doesn't write it, this is the default of the datasheet
    {0x57, 0x83},
    // Colour saturation
    {0x60, 0x91},
    {0x62, 0x91},
    // Breezeway, front porch, first line
    {0x69, 0x19},
    {0x6c, 0x24},
    {0x73, 0x14},
    {0x74, 0x04}, // Miscellaneous
    // Blank level outside of the picture
    {0x7c, 0x3C},
    {0x7d, 0x00},
    // WSS (aspect ratio signal): setup, 4:3 and its checksum for both fields, lines
    {0x80, 0x67},
    {0x81, 0x21},
    {0x82, 0x0C},
    {0x83, 0x18},
    {0x85, 0x00},
    {0x86, 0x18},
    {0x88, 0x00},
    {0x89, 0x13},
    {0x8a, 0x13},
    {0x9b, 0x00},
    // Closed captions
    {0xb2, 0x55},
};

static const Register hdtv480pRegisters[] = {
    {0x0a, 0x10}, // Bridge bypass
    // HDTV, progressive, YUV input. With the matrix bypass bit (0x93 bit 6) set by palRegisters this gives 0x483e, which is
    // what a retail 1.4 uses for 480p
    {0x92, 0x3E},
    // Porches/HSync width/Luma offset
    {0x94, 0x3F},
    {0x95, 0x2D},
    {0x96, 0x3B},
    {0x97, 0x00},
    {0x98, 0x1B},
    {0x99, 0x03},
    // Colour scaling
    {0xA2, 0x4D},
    {0xA4, 0x96},
    {0xA6, 0x1D},
    {0xA8, 0x58},
    {0xAA, 0x8A},
    {0xAC, 0x4A},
    // Horizontal start
    {0xB8, 0xBE},
};

// Retail BIOS values, as documented by the OXOS project (https://github.com/kooscode/oxos, GPLv2)
static const Register hdtv720pRegisters[] = {
    {0x0d, 0x20},
    // HDTV, progressive, YUV input
    {0x92, 0x2E},
    {0x93, 0x58},
    // Porches/HSync width/Luma offset
    {0x94, 0x28},
    {0x95, 0x46},
    {0x96, 0xDC},
    {0x97, 0x00},
    {0x98, 0x2C},
    {0x99, 0x06},
    {0x9A, 0x00},
    {0x9B, 0x40},
    // Colour matrix is bypassed, only the scaling is used
    {0xA2, 0x00},
    {0xA3, 0x00},
    {0xA4, 0x00},
    {0xA5, 0x00},
    {0xA6, 0x00},
    {0xA7, 0x00},
    {0xA8, 0x9D},
    {0xAA, 0xA5},
    {0xAC, 0x9D},
    {0xB2, 0x00},
    {0xB3, 0x00},
    // Horizontal start (370), active pixels (1280), vertical start (24), active lines (720)
    {0xB8, 0x72},
    {0xB9, 0x01},
    {0xBA, 0x00},
    {0xBB, 0x05},
    {0xBC, 0x18},
    {0xBD, 0x00},
    {0xBE, 0xD0},
    {0xBF, 0x02},
};

// Nothing uses this yet
static const Register hdtv1080iRegisters[] = {
    {0x0a, 0x10}, // Bridge bypass
    {0x92, 0xBE}, // HDTV, interlaced, YUV input
    // Porches/HSync width/Luma offset
    {0x94, 0x2C},
    {0x95, 0x2C},
    {0x96, 0x58},
    {0x97, 0x00},
    {0x98, 0x6C},
    {0x99, 0x08},
    // Colour scaling
    {0xA2, 0x36},
    {0xA4, 0xB7},
    {0xA6, 0x13},
    {0xA8, 0x58},
    {0xAA, 0x8A},
    {0xAC, 0x4A},
    // Horizontal start
    {0xB8, 0xBE},
};

static void setRegisters(uint8_t* regs, const Register* values, int count) {
    for (int i = 0; i < count; i++) {
        regs[values[i].address] = values[i].value;
    }
}
#define SET_REGISTERS(regs, values) setRegisters(regs, values, sizeof(values) / sizeof(values[0]))

// The lowest byte goes first
static void setRegister16(uint8_t* regs, uint8_t address, uint16_t value) {
    regs[address]     = value;
    regs[address + 1] = value >> 8;
}

static void setRegister32(uint8_t* regs, uint8_t address, uint32_t value) {
    setRegister16(regs, address, value);
    setRegister16(regs, address + 2, value >> 16);
}

// NULL if there is no memory left
static uint8_t* createRegisters(void) {
    uint8_t* regs = calloc(1, FOCUS_REGISTER_COUNT);

    if (regs != NULL) {
        SET_REGISTERS(regs, palRegisters);
    }
    return regs;
}

// ----------------------------------------------------------------------------
// The pixel clock is made in two steps:
// - The NCO multiplies the reference clock by a fraction. HDTV doesn't need one.
// - The PLL divides that by N, multiplies it by M and divides it by P

#define REFERENCE_CLOCK 27000000 // Hz

static void setNCO(uint8_t* regs, uint32_t numerator, uint32_t denominator) {
    setRegister32(regs, 0x10, numerator);
    setRegister32(regs, 0x14, denominator);
}

static void setPLL(uint8_t* regs, int m, int n, int p) {
    setRegister16(regs, 0x18, m - 17);
    setRegister16(regs, 0x1A, n - 1);
    regs[0x1C] = p - 1;
    regs[0x1D] = p - 1;
}

// The picture of the GPU has to take exactly as long as the one of the TV, so the clocks have the same ratio as the number
// of pixels. Returns false if there is no setting for this pixel clock.
static bool calculateClocks(uint8_t* regs, uint32_t gpuPixels, uint32_t tvPixels, int pixelClock) {
    // The output clock can't be over 150 MHz. The lower P is, the more stable the PLL (theoretically)
    for (int p = 4; p < 6; p++) {
        const uint32_t denominator = tvPixels * p;
        const int      ncoClock    = ((uint64_t)REFERENCE_CLOCK * gpuPixels + denominator / 2) / denominator;

        for (int n = 2; n < 270; n++) {
            const int inputClock = ncoClock / n;

            if (inputClock < 100000 || inputClock > 1000000) { // The range of the PLL
                continue;
            }

            const int m        = (pixelClock * p + inputClock / 2) / inputClock; // The closest one
            const int pllClock = inputClock * m;
            const int error    = pllClock / p - pixelClock;

            if (pllClock >= 100000000 && pllClock <= 300000000 && error >= -1 && error <= 1) {
                setNCO(regs, gpuPixels, denominator);
                setPLL(regs, m, n, p);
                return true;
            }
        }
    }
    return false;
}

// ----------------------------------------------------------------------------

bool focus_calc_hdtv_mode(xbox_hdtv_mode hdtv_mode, void** encoder_regs) {
    uint8_t* regs = createRegisters();

    if (regs == NULL) {
        return false;
    }

    // Uncomment for HDTV 480p colour bars
    // regs[0x0d] |= 0x02;

    regs[0xa1] = 0x04; // Turn on the HDTV clock, and turn off the SDTV one
    setNCO(regs, 0, 0);

    switch (hdtv_mode) {
    case HDTV_480p:
        SET_REGISTERS(regs, hdtv480pRegisters);
        setPLL(regs, 1000, 125, 8); // 27 MHz
        break;
    case HDTV_720p:
        SET_REGISTERS(regs, hdtv720pRegisters);
        setPLL(regs, 297, 27, 4); // 74.25 MHz
        regs[0x19] |= 0x40;       // Straight from the reference clock, without the NCO
        break;
    case HDTV_1080i:
        SET_REGISTERS(regs, hdtv1080iRegisters);
        setPLL(regs, 1100, 200, 2); // 74.25 MHz
        break;
    }
    *encoder_regs = regs;
    return true;
}

// The encoder makes the picture smaller or bigger, so that it fits in the part of the screen that the TV shows
static void setScale(uint8_t* regs, int width, int gpuLines, int tvActivePixels, int tvLines) {
    const int horizontalScale = 128 * (tvActivePixels - width) / width;

    setRegister16(regs, 0x04, width + 64);

    // 65536 is the original size. That bit isn't in the register: it only has what comes after the point.
    setRegister16(regs, 0x06, tvLines * 65536 / gpuLines);
    if (tvLines > gpuLines) {
        regs[0x38] = 0x82; // FIFO_LAT (FIFO latency), for making it bigger
    }

    // One register for making it smaller, and one for making it bigger
    regs[0x08] = tvActivePixels > width ? 0 : horizontalScale;
    regs[0x09] = tvActivePixels > width ? horizontalScale : 0;
}

static void setOutput(uint8_t* regs, xbox_av_type avType) {
    if (avType == AV_SVIDEO || avType == AV_COMPOSITE) {
        regs[0x92] = 0xC4;  // YUV input, SVIDEO/COMPOSITE
        regs[0x93] |= 0x40; // YUV matrix bypass

        // Colour scaling. 0x100 is the original value, the input is already YUV
        setRegister16(regs, 0xA8, 0x100);
        setRegister16(regs, 0xAA, 0x100);
        setRegister16(regs, 0xAC, 0x100);
    } else {
        regs[0x92] = 0xC1; // RGB input
        regs[0x93] &= ~0x40;

        // Colour matrix, RGB to YUV
        regs[0xA2] = 0x4D;
        regs[0xA4] = 0x96;
        regs[0xA6] = 0x1D;
        // Colour scaling
        regs[0xA8] = 0xA0;
        regs[0xAA] = 0xDB;
        regs[0xAC] = 0x7E;
    }
}

bool focus_calc_mode(const xbox_video_mode* mode, struct riva_regs* riva_out) {
    const bool isNTSC         = mode->tv_encoding == TV_ENC_NTSC; // The rest is PAL
    const int  tvPixels       = isNTSC ? 858 : 864;               // Per line
    const int  tvLines        = isNTSC ? 525 : 625;
    const int  tvActivePixels = (isNTSC ? 710 : 702) * (1.0 - mode->hoc);
    const int  tvActiveLines  = (isNTSC ? 480 : 576) * (1.0 - mode->voc);
    const int  gpuPixels      = mode->xres * 5 / 4;
    const int  gpuLines       = mode->yres * tvLines / tvActiveLines;
    const int  total          = gpuPixels * gpuLines;
    const int  pixelClock     = isNTSC ? (uint64_t)total * 5994 / 100 : total * 50; // 59.94 or 50 Hz
    uint8_t*   regs           = createRegisters();

    if (regs == NULL) {
        return false;
    }

    // Uncomment for SDTV colour bars
    // regs[0x45] = 0x02;

    if (isNTSC) {
        SET_REGISTERS(regs, ntscRegisters);
    }
    setOutput(regs, mode->av_type);
    setScale(regs, mode->xres, gpuLines, tvActivePixels, tvLines);
    if (calculateClocks(regs, total, tvPixels * tvLines, pixelClock) == false) {
        free(regs);
        return false;
    }
    riva_out->encoder_regs   = regs;

    // Guesswork: the sync starts just before 95%
    riva_out->ext.vsyncstart = (gpuLines * 95 - 1) / 100;
    riva_out->ext.hsyncstart = (gpuPixels * 95 - 1) / 100;
    riva_out->ext.htotal     = gpuPixels - 1;
    riva_out->ext.vtotal     = gpuLines - 1;
    return true;
}
