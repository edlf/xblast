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
    {         FOCUS_INPUT_WIDTH, 0x80},
    {     FOCUS_INPUT_WIDTH + 1, 0x02},
    {      FOCUS_VERTICAL_SCALE, 0xAA},
    {  FOCUS_VERTICAL_SCALE + 1, 0x0A},
    {             FOCUS_ENLARGE, 0x10},
    // Commands, and the input interface
    {             FOCUS_COMMAND, 0x03},
    {         FOCUS_COMMAND + 1, 0x21},
    {                FOCUS_MISC, 0x15},
    {            FOCUS_MISC + 1, 0x04},
    // Flicker filter
    {      FOCUS_FLICKER_FILTER, 0x10},
    // FIFO latency
    {        FOCUS_FIFO_LATENCY, 0xA4},
    // Chroma frequency: 4.43361875 MHz
    {    FOCUS_CHROMA_FREQUENCY, 0x2A},
    {FOCUS_CHROMA_FREQUENCY + 1, 0x09},
    {FOCUS_CHROMA_FREQUENCY + 2, 0x8A},
    {FOCUS_CHROMA_FREQUENCY + 3, 0xCB},
    {             FOCUS_MISC_46, 0x8D}, // Miscellaneous
    // HSync width, burst width, back porch, burst amplitude
    {         FOCUS_HSYNC_WIDTH, 0x7C},
    {         FOCUS_BURST_WIDTH, 0x3C},
    {          FOCUS_BACK_PORCH, 0x9A},
    {            FOCUS_BURST_CB, 0x2F},
    {            FOCUS_BURST_CR, 0x21},
    {             FOCUS_MISC_4D, 0x01}, // Miscellaneous
    // Black, blank and white level
    {         FOCUS_BLACK_LEVEL, 0x3F},
    {         FOCUS_BLANK_LEVEL, 0x3E},
    {     FOCUS_BLANK_LEVEL + 1, 0x03},
    {         FOCUS_WHITE_LEVEL, 0xC8},
    // Colour saturation
    {             FOCUS_GAIN_CB, 0x9D},
    {             FOCUS_GAIN_CR, 0x9D},
    // Breezeway, front porch, first line
    {           FOCUS_BREEZEWAY, 0x1A},
    {         FOCUS_FRONT_PORCH, 0x1E},
    {          FOCUS_FIRST_LINE, 0x15},
    {             FOCUS_MISC_74, 0x49}, // Miscellaneous
    // Sync level, blank level outside of the picture
    {          FOCUS_SYNC_LEVEL, 0x10},
    {     FOCUS_VBI_BLANK_LEVEL, 0x3E},
    { FOCUS_VBI_BLANK_LEVEL + 1, 0x03},
    // WSS (aspect ratio signal): setup, 4:3 for both fields, lines, level
    {          FOCUS_WSS_CONFIG, 0x57},
    {           FOCUS_WSS_CLOCK, 0x2F},
    {       FOCUS_WSS_CLOCK + 1, 0x07},
    {      FOCUS_WSS_DATA_1 + 2, 0x08},
    {      FOCUS_WSS_DATA_0 + 2, 0x08},
    {          FOCUS_WSS_LINE_1, 0x16},
    {          FOCUS_WSS_LINE_0, 0x16},
    {           FOCUS_WSS_LEVEL, 0x9C},
    {       FOCUS_WSS_LEVEL + 1, 0x03},
    // YUV input, SVIDEO/COMPOSITE, YUV matrix bypass
    {       FOCUS_VIDEO_CONTROL, 0xC4},
    {   FOCUS_VIDEO_CONTROL + 1, 0x48},
    {                      0x9b, 0x80},
    // DAC routing, SDTV clock
    {         FOCUS_DAC_CONTROL, 0xE4},
    {           FOCUS_POWER + 1, 0x02},
    // Closed captions
    {     FOCUS_CAPTION_CONTROL, 0xD7},
    { FOCUS_CAPTION_CONTROL + 1, 0x05},
    {    FOCUS_CAPTION_BLANKING, 0xF0},
    // Luma bandwidth
    {      FOCUS_LUMA_BANDWIDTH, 0xEE},
    // The retail BIOS doesn't write these, they are from Cromwell
    {                FOCUS_GPIO, 0x0C},
    {            FOCUS_GPIO + 1, 0x01},
    {                      0x2e, 0x08},
    {                      0x2f, 0x11},
    {                      0x31, 0x0F},
    {                  FOCUS_ID, 0x05},
    {              FOCUS_ID + 1, 0xFE},
    {              FOCUS_STATUS, 0x0B},
    {          FOCUS_STATUS + 1, 0x80},
    {                      0x52, 0x17},
    {                      0x53, 0x21},
    {                      0x54, 0x1B},
    {                      0x55, 0x1B},
    {                      0x56, 0x24},
    {          FOCUS_LINE_COUNT, 0x9C},
    {      FOCUS_LINE_COUNT + 1, 0x01},
    {                      0x59, 0x3E},
    {                      0x5a, 0x0F},
    {                      0x5b, 0x0F},
    {                      0x5c, 0x60},
    {                      0x5d, 0x05},
    {                      0x61, 0x04},
    {                      0x63, 0x01},
    {                      0x64, 0x02},
    {                      0x66, 0x0A},
    {                      0x67, 0x05},
    {                      0x6a, 0xFF},
    {                      0x6b, 0x03},
    {                      0x6d, 0x0F},
    {                      0x6e, 0x78},
    {         FOCUS_PIXEL_COUNT, 0xB1},
    {     FOCUS_PIXEL_COUNT + 1, 0x04},
    {                      0x77, 0xA3},
    {                      0x78, 0xC8},
    {                      0x79, 0x15},
    {                      0x7a, 0x05},
    {                      0x7b, 0x15},
    {             FOCUS_VERSION, 0x20},
};

// What NTSC needs on top of palRegisters, also from the retail BIOS (5838, 640x480 NTSC-M)
static const Register ntscRegisters[] = {
    {         FOCUS_COMMAND + 1, 0x20},
    // Chroma frequency: 3.579545 MHz
    {    FOCUS_CHROMA_FREQUENCY, 0x21},
    {FOCUS_CHROMA_FREQUENCY + 1, 0xF0},
    {FOCUS_CHROMA_FREQUENCY + 2, 0x7C},
    {FOCUS_CHROMA_FREQUENCY + 3, 0x1F},
    {             FOCUS_MISC_46, 0x89}, // Miscellaneous
    // Burst width, back porch, burst amplitude
    {         FOCUS_BURST_WIDTH, 0x40},
    {          FOCUS_BACK_PORCH, 0x80},
    {            FOCUS_BURST_CB, 0x3E},
    {            FOCUS_BURST_CR, 0x00},
    // Black and blank level
    {         FOCUS_BLACK_LEVEL, 0x46},
    {     FOCUS_BLACK_LEVEL + 1, 0x02},
    {         FOCUS_BLANK_LEVEL, 0x3C},
    {     FOCUS_BLANK_LEVEL + 1, 0x00},
    // Number of lines: 525. The retail BIOS doesn't write it, this is the default of the datasheet
    {          FOCUS_LINE_COUNT, 0x83},
    // Colour saturation
    {             FOCUS_GAIN_CB, 0x91},
    {             FOCUS_GAIN_CR, 0x91},
    // Breezeway, front porch, first line
    {           FOCUS_BREEZEWAY, 0x19},
    {         FOCUS_FRONT_PORCH, 0x24},
    {          FOCUS_FIRST_LINE, 0x14},
    {             FOCUS_MISC_74, 0x04}, // Miscellaneous
    // Blank level outside of the picture
    {     FOCUS_VBI_BLANK_LEVEL, 0x3C},
    { FOCUS_VBI_BLANK_LEVEL + 1, 0x00},
    // WSS (aspect ratio signal): setup, 4:3 and its checksum for both fields, lines
    {          FOCUS_WSS_CONFIG, 0x67},
    {           FOCUS_WSS_CLOCK, 0x21},
    {       FOCUS_WSS_CLOCK + 1, 0x0C},
    {          FOCUS_WSS_DATA_1, 0x18},
    {      FOCUS_WSS_DATA_1 + 2, 0x00},
    {          FOCUS_WSS_DATA_0, 0x18},
    {      FOCUS_WSS_DATA_0 + 2, 0x00},
    {          FOCUS_WSS_LINE_1, 0x13},
    {          FOCUS_WSS_LINE_0, 0x13},
    {                      0x9b, 0x00},
    // Closed captions
    {     FOCUS_CAPTION_CONTROL, 0x55},
};

static const Register hdtv480pRegisters[] = {
    {             FOCUS_BYPASS, 0x10}, // Bridge bypass
    // HDTV, progressive, YUV input. With the matrix bypass bit (bit 6 of FOCUS_VIDEO_CONTROL + 1) set by palRegisters this
    // gives 0x483e, which is what a retail 1.4 uses for 480p
    {      FOCUS_VIDEO_CONTROL, 0x3E},
    // Porches/HSync width/Luma offset
    {      FOCUS_HD_SYNC_PORCH, 0x3F},
    {  FOCUS_HD_SYNC_PORCH + 1, 0x2D},
    {    FOCUS_HD_PORCH_OFFSET, 0x3B},
    {FOCUS_HD_PORCH_OFFSET + 1, 0x00},
    {      FOCUS_HD_SYNC_DELAY, 0x1B},
    {  FOCUS_HD_SYNC_DELAY + 1, 0x03},
    // Colour scaling
    {         FOCUS_MATRIX_RED, 0x4D},
    {       FOCUS_MATRIX_GREEN, 0x96},
    {        FOCUS_MATRIX_BLUE, 0x1D},
    {          FOCUS_SCALE_RED, 0x58},
    {        FOCUS_SCALE_GREEN, 0x8A},
    {         FOCUS_SCALE_BLUE, 0x4A},
    // Horizontal start
    {     FOCUS_HD_FIRST_PIXEL, 0xBE},
};

// Retail BIOS values, as documented by the OXOS project (https://github.com/kooscode/oxos, GPLv2)
static const Register hdtv720pRegisters[] = {
    {        FOCUS_COMMAND + 1, 0x20},
    // HDTV, progressive, YUV input
    {      FOCUS_VIDEO_CONTROL, 0x2E},
    {  FOCUS_VIDEO_CONTROL + 1, 0x58},
    // Porches/HSync width/Luma offset
    {      FOCUS_HD_SYNC_PORCH, 0x28},
    {  FOCUS_HD_SYNC_PORCH + 1, 0x46},
    {    FOCUS_HD_PORCH_OFFSET, 0xDC},
    {FOCUS_HD_PORCH_OFFSET + 1, 0x00},
    {      FOCUS_HD_SYNC_DELAY, 0x2C},
    {  FOCUS_HD_SYNC_DELAY + 1, 0x06},
    {                     0x9A, 0x00},
    {                     0x9B, 0x40},
    // Colour matrix is bypassed, only the scaling is used
    {         FOCUS_MATRIX_RED, 0x00},
    {     FOCUS_MATRIX_RED + 1, 0x00},
    {       FOCUS_MATRIX_GREEN, 0x00},
    {   FOCUS_MATRIX_GREEN + 1, 0x00},
    {        FOCUS_MATRIX_BLUE, 0x00},
    {    FOCUS_MATRIX_BLUE + 1, 0x00},
    {          FOCUS_SCALE_RED, 0x9D},
    {        FOCUS_SCALE_GREEN, 0xA5},
    {         FOCUS_SCALE_BLUE, 0x9D},
    {    FOCUS_CAPTION_CONTROL, 0x00},
    {FOCUS_CAPTION_CONTROL + 1, 0x00},
    // Horizontal start (370), active pixels (1280), vertical start (24), active lines (720)
    {     FOCUS_HD_FIRST_PIXEL, 0x72},
    { FOCUS_HD_FIRST_PIXEL + 1, 0x01},
    {           FOCUS_HD_WIDTH, 0x00},
    {       FOCUS_HD_WIDTH + 1, 0x05},
    {      FOCUS_HD_FIRST_LINE, 0x18},
    {  FOCUS_HD_FIRST_LINE + 1, 0x00},
    {          FOCUS_HD_HEIGHT, 0xD0},
    {      FOCUS_HD_HEIGHT + 1, 0x02},
};

// Nothing uses this yet
static const Register hdtv1080iRegisters[] = {
    {             FOCUS_BYPASS, 0x10}, // Bridge bypass
    {      FOCUS_VIDEO_CONTROL, 0xBE}, // HDTV, interlaced, YUV input
    // Porches/HSync width/Luma offset
    {      FOCUS_HD_SYNC_PORCH, 0x2C},
    {  FOCUS_HD_SYNC_PORCH + 1, 0x2C},
    {    FOCUS_HD_PORCH_OFFSET, 0x58},
    {FOCUS_HD_PORCH_OFFSET + 1, 0x00},
    {      FOCUS_HD_SYNC_DELAY, 0x6C},
    {  FOCUS_HD_SYNC_DELAY + 1, 0x08},
    // Colour scaling
    {         FOCUS_MATRIX_RED, 0x36},
    {       FOCUS_MATRIX_GREEN, 0xB7},
    {        FOCUS_MATRIX_BLUE, 0x13},
    {          FOCUS_SCALE_RED, 0x58},
    {        FOCUS_SCALE_GREEN, 0x8A},
    {         FOCUS_SCALE_BLUE, 0x4A},
    // Horizontal start
    {     FOCUS_HD_FIRST_PIXEL, 0xBE},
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
    setRegister32(regs, FOCUS_NCO_NUMERATOR, numerator);
    setRegister32(regs, FOCUS_NCO_DENOMINATOR, denominator);
}

static void setPLL(uint8_t* regs, int m, int n, int p) {
    setRegister16(regs, FOCUS_PLL_M, m - 17);
    setRegister16(regs, FOCUS_PLL_N, n - 1);
    regs[FOCUS_PLL_P]     = p - 1;
    regs[FOCUS_PLL_P + 1] = p - 1;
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
    // regs[FOCUS_COMMAND + 1] |= 0x02;

    regs[FOCUS_POWER + 1] = 0x04; // Turn on the HDTV clock, and turn off the SDTV one
    setNCO(regs, 0, 0);

    switch (hdtv_mode) {
    case HDTV_480p:
        SET_REGISTERS(regs, hdtv480pRegisters);
        setPLL(regs, 1000, 125, 8); // 27 MHz
        break;
    case HDTV_720p:
        SET_REGISTERS(regs, hdtv720pRegisters);
        setPLL(regs, 297, 27, 4);      // 74.25 MHz
        regs[FOCUS_PLL_M + 1] |= 0x40; // Straight from the reference clock, without the NCO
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

    setRegister16(regs, FOCUS_INPUT_WIDTH, width + 64);

    // 65536 is the original size. That bit isn't in the register: it only has what comes after the point.
    setRegister16(regs, FOCUS_VERTICAL_SCALE, tvLines * 65536 / gpuLines);
    if (tvLines > gpuLines) {
        regs[FOCUS_FIFO_LATENCY] = 0x82; // For making it bigger
    }

    // One register for making it smaller, and one for making it bigger
    regs[FOCUS_SHRINK]  = tvActivePixels > width ? 0 : horizontalScale;
    regs[FOCUS_ENLARGE] = tvActivePixels > width ? horizontalScale : 0;
}

static void setOutput(uint8_t* regs, xbox_av_type avType) {
    if (avType == AV_SVIDEO || avType == AV_COMPOSITE) {
        regs[FOCUS_VIDEO_CONTROL] = 0xC4;      // YUV input, SVIDEO/COMPOSITE
        regs[FOCUS_VIDEO_CONTROL + 1] |= 0x40; // YUV matrix bypass

        // Colour scaling. 0x100 is the original value, the input is already YUV
        setRegister16(regs, FOCUS_SCALE_RED, 0x100);
        setRegister16(regs, FOCUS_SCALE_GREEN, 0x100);
        setRegister16(regs, FOCUS_SCALE_BLUE, 0x100);
    } else {
        regs[FOCUS_VIDEO_CONTROL] = 0xC1; // RGB input
        regs[FOCUS_VIDEO_CONTROL + 1] &= ~0x40;

        // Colour matrix, RGB to YUV
        regs[FOCUS_MATRIX_RED]   = 0x4D;
        regs[FOCUS_MATRIX_GREEN] = 0x96;
        regs[FOCUS_MATRIX_BLUE]  = 0x1D;
        // Colour scaling
        regs[FOCUS_SCALE_RED]    = 0xA0;
        regs[FOCUS_SCALE_GREEN]  = 0xDB;
        regs[FOCUS_SCALE_BLUE]   = 0x7E;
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
    // regs[FOCUS_MISC_45] = 0x02;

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
