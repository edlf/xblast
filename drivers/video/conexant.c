// SPDX-License-Identifier: GPL-2.0-only

/*
 * linux/drivers/video/riva/conexant.c - Xbox driver for conexant chip
 *
 * Maintainer: Oliver Schwartz <Oliver.Schwartz@gmx.de>
 *
 * Contributors:
 *
 * Known bugs and issues:
 *
 *      none
 */

#include "conexant.h"
#include "string.h"
#include "xblast/settings/xblastSettingsDefs.h"
#include <stdbool.h>
#include <stdlib.h>

/* "Input" is the picture that the GPU sends, "output" is the signal for the TV. A clock is a pixel for the input, and half
 * a pixel for the output. */

#define REGISTER_COUNT 0x69
#define ADR(x)         (((x) - CONEXANT_FIRST_REGISTER) / 2)

#define PLL_BASE 13.5e6 // Hz
#define PLL_MAX  36     // 36 / 6 * 13.5 MHz = 81 MHz, just above the limit

// CONEXANT_HDTV
#define HDTV_EN               0x80
#define RPR_SYNC_DIS          0x20
#define GY_SYNC_DIS           0x10
#define BPB_SYNC_DIS          0x08
#define HD_SYNC_EDGE          0x04
#define RASTER_SEL(selection) (selection)

// CONEXANT_HIGHEST_BITS
#define PLL_32CLK 0x20 // 3:2 clocking mode

// CONEXANT_TIMING_RESET
#define EN_REG_RD 0x40
#define EN_SCART  0x08
#define EACTIVE   0x04
#define FLD_MODE  0x02 // How it finds out which field it is, this is the default

// CONEXANT_TV_STANDARD
#define PAL_MD    0x20
#define VSYNC_DUR 0x08
#define LINES_625 0x04
#define SETUP     0x02

// CONEXANT_DACS
#define SLAVER  0x20
#define DACDISD 0x08
#define DACDISC 0x04

// CONEXANT_INPUT_MODE
#define IN_MODE_RGB 0x98 // 24 bits, multiplexed
#define IN_MODE_YUV 0x9C // Same, with the same gains as RGB per datasheet appendix C

// CONEXANT_OUTPUT_ROUTING
#define OUT_MUX(a, b, c, d) ((a) | (b) << 2 | (c) << 4 | (d) << 6)

// CONEXANT_OUTPUT_MODE
#define OUT_MODE_CVBS       0x00
#define OUT_MODE_COMPONENTS 0x0C // RGB, SCART and HDTV

typedef struct {
    double   burstFrequency; // Hz, everything until activeLines is in seconds
    double   burstStart;
    double   burstEnd;
    double   hsyncWidth;
    double   linePeriod;
    double   activeBegin;
    double   imageCenter;
    double   blankBeginToHsync;
    uint32_t activeLines; // Per field, a picture has two of them
    double   totalLines;
    uint8_t  mode; // CONEXANT_TV_STANDARD
} TVStandard;

static const TVStandard standards[] = {
    [TV_ENC_NTSC]     = {3579545.00, 0.0000053, 0.00000782, 0.0000047, 0.000063555, 0.0000094, 0.000035667, 0.0000015, 243, 262.5,                      SETUP | VSYNC_DUR},
    [TV_ENC_NTSC60]   = {3579545.00, 0.0000053, 0.00000782, 0.0000047, 0.000064000, 0.0000094, 0.000035667, 0.0000015, 243, 262.5,                              VSYNC_DUR},
    [TV_ENC_PALBDGHI] = {4433618.75, 0.0000056, 0.00000785, 0.0000047, 0.000064000, 0.0000105, 0.000036407, 0.0000015, 288, 312.5,                     PAL_MD | LINES_625},
    [TV_ENC_PALN]     = {4433618.75, 0.0000056, 0.00000785, 0.0000047, 0.000064000, 0.0000094, 0.000035667, 0.0000015, 288, 312.5, PAL_MD | SETUP | LINES_625 | VSYNC_DUR},
    [TV_ENC_PALNC]    = {3582056.25, 0.0000056, 0.00000811, 0.0000047, 0.000064000, 0.0000105, 0.000036407, 0.0000015, 288, 312.5,                     PAL_MD | LINES_625},
    [TV_ENC_PALM]     = {3575611.88, 0.0000058, 0.00000832, 0.0000047, 0.000063555, 0.0000094, 0.000035667, 0.0000015, 243, 262.5,             PAL_MD | SETUP | VSYNC_DUR},
    [TV_ENC_PAL60]    = {4433619.49, 0.0000053, 0.00000755, 0.0000047, 0.000063555, 0.0000105, 0.000036407, 0.0000015, 243, 262.5,                     PAL_MD | VSYNC_DUR},
};

// The ones that aren't here are 0
static const uint8_t defaultRegisters[REGISTER_COUNT] = {
    [ADR(CONEXANT_INPUT_OPTIONS)]            = 0x28,
    [ADR(CONEXANT_ADAPTIVE_FILTER)]          = 0x80,
    [ADR(CONEXANT_ADAPTIVE_THRESHOLDS)]      = 0xE4,
    [ADR(CONEXANT_OUTPUT_GAIN_Y)]            = 0x80,
    [ADR(CONEXANT_OUTPUT_GAIN_U)]            = 0x80,
    [ADR(CONEXANT_OUTPUT_GAIN_V)]            = 0x80,
    [ADR(CONEXANT_SECAM_SUBCARRIER)]         = 0x13,
    [ADR(CONEXANT_SECAM_SUBCARRIER + 2)]     = 0xDA,
    [ADR(CONEXANT_SECAM_SUBCARRIER + 4)]     = 0x4B,
    [ADR(CONEXANT_SECAM_SUBCARRIER + 6)]     = 0x28,
    [ADR(CONEXANT_SECAM_DR_MAX)]             = 0xA3,
    [ADR(CONEXANT_SECAM_DR_MIN)]             = 0x9F,
    [ADR(CONEXANT_SECAM_DR_HIGH_BITS)]       = 0x25,
    [ADR(CONEXANT_SECAM_DB_MAX)]             = 0xA3,
    [ADR(CONEXANT_SECAM_DB_MIN)]             = 0x9F,
    [ADR(CONEXANT_SECAM_DB_HIGH_BITS)]       = 0x25,
    [ADR(CONEXANT_CAPTION_LINES)]            = 0x44,
    [ADR(CONEXANT_WSS_DATA)]                 = 0xC7,
    [ADR(CONEXANT_WSS_CLOCK)]                = 0x41,
    [ADR(CONEXANT_WSS_CLOCK + 2)]            = 0x35,
    [ADR(CONEXANT_WSS_CLOCK + 4)]            = 0x03,
    [ADR(CONEXANT_TIMING_RESET)]             = 0x46,
    [ADR(CONEXANT_INPUT_HSYNC)]              = 0x02,
    [ADR(CONEXANT_INPUT_VSYNC)]              = 0x01,
    [ADR(CONEXANT_OUTPUT_CLOCKS)]            = 0x60,
    [ADR(CONEXANT_ACTIVE_PIXELS)]            = 0x88,
    [ADR(CONEXANT_HSYNC_WIDTH)]              = 0x8A,
    [ADR(CONEXANT_BURST_START)]              = 0xA6,
    [ADR(CONEXANT_BURST_END)]                = 0x68,
    [ADR(CONEXANT_OUTPUT_LINE_BLANK)]        = 0xC1,
    [ADR(CONEXANT_OUTPUT_FIELD_BLANK)]       = 0x2E,
    [ADR(CONEXANT_OUTPUT_ACTIVE_LINES)]      = 0xF2,
    [ADR(CONEXANT_OUTPUT_HIGH_BITS)]         = 0x27,
    [ADR(CONEXANT_INPUT_CLOCKS)]             = 0xB0,
    [ADR(CONEXANT_INPUT_LINE_BLANK)]         = 0x0A,
    [ADR(CONEXANT_INPUT_CLOCKS_HIGH_BITS)]   = 0x0B,
    [ADR(CONEXANT_INPUT_LINES)]              = 0x71,
    [ADR(CONEXANT_INPUT_FIELD_BLANK)]        = 0x5A,
    [ADR(CONEXANT_INPUT_ACTIVE_LINES)]       = 0xE0,
    [ADR(CONEXANT_INPUT_LINES_HIGH_BITS)]    = 0x36,
    [ADR(CONEXANT_VERTICAL_SCALE_HIGH_BITS)] = 0x50,
    [ADR(CONEXANT_PLL_FRACTION)]             = 0x72,
    [ADR(CONEXANT_PLL_FRACTION + 2)]         = 0x1C,
    [ADR(CONEXANT_PLL)]                      = 0x0D,
    [ADR(CONEXANT_TV_STANDARD)]              = 0x24,
    [ADR(CONEXANT_SYNC_LEVEL)]               = 0xF0,
    [ADR(CONEXANT_BURST_LEVEL)]              = 0x58,
    [ADR(CONEXANT_LEVEL_CR)]                 = 0x81,
    [ADR(CONEXANT_LEVEL_CB)]                 = 0x49,
    [ADR(CONEXANT_LEVEL_Y)]                  = 0x8C,
    [ADR(CONEXANT_SUBCARRIER)]               = 0x0C,
    [ADR(CONEXANT_SUBCARRIER + 2)]           = 0x8C,
    [ADR(CONEXANT_SUBCARRIER + 4)]           = 0x79,
    [ADR(CONEXANT_SUBCARRIER + 6)]           = 0x26,
    [ADR(CONEXANT_SUBCARRIER_PHASE)]         = 0x52,
    [ADR(CONEXANT_DACS)]                     = 0x24,
    [ADR(CONEXANT_OUTPUT)]                   = 0x01,
    [ADR(CONEXANT_INPUT_MODE)]               = 0x9C,
    [ADR(CONEXANT_FLICKER_FILTER)]           = 0x9B,
    [ADR(CONEXANT_LUMA_FILTER)]              = 0xC0,
    [ADR(CONEXANT_CHROMA_FILTER)]            = 0xC0,
    [ADR(CONEXANT_OUTPUT_ROUTING)]           = 0x19,
    [ADR(CONEXANT_MISC)]                     = 0x40,
    // Copy protection. It's off, because CONEXANT_COPY_PROTECTION_ENABLE is 0.
    [ADR(CONEXANT_COPY_PROTECTION)]          = 0x05,
    [ADR(CONEXANT_COPY_PROTECTION + 2)]      = 0x57,
    [ADR(CONEXANT_COPY_PROTECTION + 4)]      = 0x20,
    [ADR(CONEXANT_COPY_PROTECTION + 6)]      = 0x40,
    [ADR(CONEXANT_COPY_PROTECTION + 8)]      = 0x6E,
    [ADR(CONEXANT_COPY_PROTECTION + 10)]     = 0x7E,
    [ADR(CONEXANT_COPY_PROTECTION + 12)]     = 0xF4,
    [ADR(CONEXANT_COPY_PROTECTION + 14)]     = 0x51,
    [ADR(CONEXANT_COPY_PROTECTION + 16)]     = 0x0F,
    [ADR(CONEXANT_COPY_PROTECTION + 18)]     = 0xF1,
    [ADR(CONEXANT_COPY_PROTECTION + 20)]     = 0x05,
    [ADR(CONEXANT_COPY_PROTECTION + 22)]     = 0xD3,
    [ADR(CONEXANT_COPY_PROTECTION + 24)]     = 0x78,
    [ADR(CONEXANT_COPY_PROTECTION + 26)]     = 0xA2,
    [ADR(CONEXANT_COPY_PROTECTION + 28)]     = 0x25,
    [ADR(CONEXANT_COPY_PROTECTION + 30)]     = 0x54,
    [ADR(CONEXANT_COPY_PROTECTION + 32)]     = 0xA5,
};

typedef struct {
    int32_t inputLines;        // V_LINESI
    int32_t inputClocks;       // H_CLKI, per line
    int32_t inputLineBlank;    // H_BLANKI
    int32_t inputFieldBlank;   // V_BLANKI
    int32_t outputActiveLines; // V_ACTIVEO
    int32_t outputClocks;      // H_CLKO, per line
    int32_t outputLineBlank;   // H_BLANKO
    int32_t outputFieldBlank;  // V_BLANKO
    int32_t verticalScale;     // V_SCALE
    double  clockRatio;        // 1, or 1.5 in 3:2 clocking mode
} Timing;

static double min(double a, double b) {
    return a < b ? a : b;
}

static double max(double a, double b) {
    return a > b ? a : b;
}

static double fabs(double value) {
    return value > 0 ? value : -value;
}

static bool is625Lines(const TVStandard* standard) {
    return (standard->mode & LINES_625) != 0;
}

// Only changes the bits in the mask. The value has to be shifted to its place already.
static void setBits(uint8_t* regs, uint8_t address, uint8_t mask, uint32_t value) {
    regs[ADR(address)] = (regs[ADR(address)] & ~mask) | (value & mask);
}

// ----------------------------------------------------------------------------
// HDTV and VGA: the picture isn't converted, only the outputs have to be set up

// NULL if there is no memory left
static uint8_t* createDirectRegisters(uint8_t pll, uint8_t inputMode) {
    uint8_t* regs = calloc(1, REGISTER_COUNT);

    if (regs == NULL) {
        return NULL;
    }
    // Protect against overclocking, and 0 will cause a burnout ...
    if (pll > PLL_MAX) {
        pll = PLL_MAX;
    } else if (pll == 0) {
        pll = 1;
    }
    regs[ADR(CONEXANT_INPUT_OPTIONS)]  = 0x48; // DRVS = 2, IN_MODE[3] = 1
    regs[ADR(CONEXANT_OUTPUT_GAIN_Y)]  = 0x80;
    regs[ADR(CONEXANT_OUTPUT_GAIN_U)]  = 0x80;
    regs[ADR(CONEXANT_OUTPUT_GAIN_V)]  = 0x80;
    regs[ADR(CONEXANT_TIMING_RESET)]   = FLD_MODE | EACTIVE | EN_REG_RD;
    regs[ADR(CONEXANT_PLL)]            = pll; // CONEXANT_PLL_FRACTION stays 0
    regs[ADR(CONEXANT_DACS)]           = SLAVER | DACDISD;
    regs[ADR(CONEXANT_INPUT_MODE)]     = inputMode;
    regs[ADR(CONEXANT_OUTPUT_ROUTING)] = OUT_MUX(1, 0, 2, 3);
    regs[ADR(CONEXANT_OUTPUT_MODE)]    = OUT_MODE_COMPONENTS;
    return regs;
}

bool conexant_calc_vga_mode(xbox_av_type av_type, uint8_t pll_int, void** reg_ptr) {
    uint8_t* regs = createDirectRegisters(pll_int, IN_MODE_RGB);

    if (regs == NULL) {
        return false;
    }
    regs[ADR(CONEXANT_HDTV)] = HDTV_EN | RPR_SYNC_DIS | BPB_SYNC_DIS | HD_SYNC_EDGE | RASTER_SEL(1);
    if (av_type == AV_VGA) { // It has its own sync signals, the other cable needs sync on green
        regs[ADR(CONEXANT_HDTV)] |= GY_SYNC_DIS;
    }
    *reg_ptr = regs;
    return true;
}

bool conexant_calc_hdtv_mode(xbox_hdtv_mode hdtv_mode, uint8_t pll_int, void** reg_ptr) {
    uint8_t* regs;

    if (xblastSettings.OSsettings.enableVGA) { // Frosty's VGA mod
        *reg_ptr = createDirectRegisters(pll_int, IN_MODE_RGB);
        return *reg_ptr != NULL;
    }

    // The GPU sends YPrPb, see datasheet table E-2. The sync is on green.
    regs = createDirectRegisters(pll_int, IN_MODE_YUV);
    if (regs == NULL) {
        return false;
    }
    regs[ADR(CONEXANT_HDTV)] = HDTV_EN | RPR_SYNC_DIS | BPB_SYNC_DIS;
    switch (hdtv_mode) {
    case HDTV_480p:
        regs[ADR(CONEXANT_HDTV)] |= HD_SYNC_EDGE | RASTER_SEL(1);
        break;
    case HDTV_720p:
        regs[ADR(CONEXANT_HDTV)] |= RASTER_SEL(2);
        regs[ADR(CONEXANT_INPUT_OPTIONS)] |= 0x01; // CSC_SEL
        break;
    case HDTV_1080i: // Nothing uses this yet
        regs[ADR(CONEXANT_HDTV)] |= RASTER_SEL(3);
        regs[ADR(CONEXANT_INPUT_OPTIONS)] |= 0x01; // CSC_SEL
        regs[ADR(CONEXANT_OUTPUT_GAIN_U)] = 0x48;
        regs[ADR(CONEXANT_OUTPUT_GAIN_V)] = 0x5b;
        break;
    }
    *reg_ptr = regs;
    return true;
}

// ----------------------------------------------------------------------------
// TV: the encoder scales the picture, and converts it to the lines and the speed of the TV standard

// Input and output have to take exactly as long. Returns 0 if that isn't possible with these values.
static uint32_t getInputClocks(const xbox_video_mode* mode, const TVStandard* standard, uint32_t lines, uint32_t outputClocks, double clockRatio) {
    const double   minLineBlankTime = 2.5e-6; // For the horizontal sync
    const uint32_t clocks           = (uint32_t)((outputClocks * clockRatio) * (standard->totalLines / lines) + 0.5);
    const uint32_t minClocks        = (uint32_t)((minLineBlankTime / standard->linePeriod) * clocks + mode->xres);

    if (fabs((double)(lines * clocks) - standard->totalLines * outputClocks * clockRatio) >= 1e-3 || clocks < minClocks || clocks >= 2048) {
        return 0;
    }
    return clocks;
}

// Finds the timing that comes closest to the overscan that we want, by trying all of them. The algorithm is from
// nvtv/calc_bt.c
static bool findTiming(const xbox_video_mode* mode, const TVStandard* standard, Timing* timing) {
    const double   range           = 0.02; // Of the overscan

    const double   totalLines      = standard->totalLines;
    const double   activeLines     = standard->activeLines;
    const double   linePeriod      = standard->linePeriod;
    const double   activePeriod    = linePeriod - (standard->blankBeginToHsync + standard->activeBegin);

    const double   minHOC          = max(mode->hoc - range, 0);
    const double   maxHOC          = mode->hoc + range;
    const double   minVOC          = max(mode->voc - range, 0);
    const double   maxVOC          = mode->voc + range;

    const uint32_t minLines        = (uint32_t)(mode->yres / ((1 - minVOC) * activeLines) * totalLines);
    const uint32_t maxLines        = min((uint32_t)(mode->yres / ((1 - maxVOC) * activeLines) * totalLines), 1023);
    const uint32_t minOutputClocks = (uint32_t)((mode->xres * 2) / ((1 - minHOC) * (activePeriod / linePeriod)));
    const uint32_t maxOutputClocks = (uint32_t)((mode->xres * 2) / ((1 - maxHOC) * (activePeriod / linePeriod)));

    bool           isFound         = false;
    double         bestError       = 0;

    for (uint32_t lines = minLines; lines <= maxLines; lines++) {
        const double outputActiveLines = (int)(((double)mode->yres * totalLines + (lines - 1)) / lines);
        const double voc               = 1 - outputActiveLines / activeLines;

        for (uint32_t outputClocks = minOutputClocks; outputClocks <= maxOutputClocks; outputClocks++) {
            // The overscan is the same with both ratios. We always had 3:2 where it is possible, so it goes first.
            double   clockRatio  = 3.0 / 2.0;
            uint32_t inputClocks = getInputClocks(mode, standard, lines, outputClocks, clockRatio);

            if (inputClocks == 0) {
                clockRatio  = 1.0;
                inputClocks = getInputClocks(mode, standard, lines, outputClocks, clockRatio);
            }
            if (inputClocks == 0) {
                continue;
            }

            const double hoc      = 1 - ((double)mode->xres / ((double)outputClocks / 2)) / (activePeriod / linePeriod);
            const double hocError = hoc - mode->hoc;
            const double vocError = voc - mode->voc;
            const double sum      = fabs(hocError) + fabs(vocError);
            const double error    = hocError * hocError + vocError * vocError + 2 * sum * sum;

            if (isFound == false || error < bestError) {
                isFound             = true;
                bestError           = error;
                timing->inputLines  = lines;
                timing->inputClocks = inputClocks;
                timing->clockRatio  = clockRatio;
            }
        }
    }
    if (isFound == false) {
        return false;
    }

    timing->outputActiveLines = (uint32_t)((mode->yres * totalLines + timing->inputLines - 1) / timing->inputLines);
    timing->outputClocks      = (uint32_t)((timing->inputLines * timing->inputClocks) / (totalLines * timing->clockRatio) + 0.5);
    return true;
}

/* The encoder has a buffer (FIFO) between the input and the output. These calculations pick the place of the picture in the
 * input lines so that it never gets full (overflow) or empty (underflow). */

#define FIFO_SIZE       1024
#define MIN_FRONT_PORCH 14
#define MIN_BACK_PORCH  4

// Sets the scale in the timing, and returns its exact value
static double calculateVerticalScale(const xbox_video_mode* mode, const TVStandard* standard, Timing* timing) {
    const double step     = 1.0 / 4096; // Of the register
    const double exact    = (double)timing->inputLines / standard->totalLines;
    double       scale    = (int)(exact * 4096.0 + .5) / 4096.0;

    timing->verticalScale = (int)((exact - 1) * 4096 + 0.5);
    if (scale >= exact) {
        return scale;
    }

    // In output clocks
    const int    outputClocks    = timing->outputClocks;
    const double drift           = (scale - exact) * standard->totalLines / exact * outputClocks;
    const double minFrontPorchIn = MIN_FRONT_PORCH / ((double)timing->inputClocks * exact) * outputClocks;
    const double frontPorchOut   = outputClocks - timing->outputLineBlank - mode->xres * 2;
    const double fifoMargin      = (FIFO_SIZE - mode->xres) * 2;

    if (frontPorchOut + fifoMargin < -drift + minFrontPorchIn) { // Overflow
        const double blankOut      = outputClocks - mode->xres * 2;
        const double blankIn       = ((double)timing->inputClocks - (double)mode->xres) / timing->inputClocks / exact * outputClocks;
        // Try forcing the drift in the opposite direction
        const double oppositeDrift = (scale + step - exact) * standard->totalLines / exact * outputClocks;

        if (blankOut + fifoMargin >= blankIn + oppositeDrift) {
            scale += step;
            timing->verticalScale = (int)((scale - 1) * 4096);
        }
        /* NOTE: If overflow and underflow can't be avoided, alternative overscan compensation ratios should be selected and
         * all calculations repeated. If that is not feasible, calculateInputLineBlank() will delay the overflow or underflow
         * as much as possible, to minimize the visible artifacts. */
    }
    return scale;
}

static int calculateInputLineBlank(const xbox_video_mode* mode, const TVStandard* standard, const Timing* timing, double scale) {
    // In input clocks
    const double exactScale    = (double)timing->inputLines / standard->totalLines;
    const double outputClocks  = timing->outputClocks;
    const double drift         = (scale - exactScale) * standard->totalLines * timing->inputClocks;
    const double blankIn       = timing->inputClocks - mode->xres;
    const double blankOut      = (outputClocks - mode->xres * 2.0) / outputClocks * exactScale * timing->inputClocks;
    const double backPorchOut  = timing->outputLineBlank / outputClocks * exactScale * timing->inputClocks;
    const double frontPorchOut = blankOut - backPorchOut;
    const double fifoMargin    = (FIFO_SIZE - mode->xres) * 2.0 / outputClocks * exactScale * timing->inputClocks;
    double       headRoom      = 32.0; // This may be excessive, but is adjusted below
    double       frontPorchIn  = max(MIN_FRONT_PORCH, min(blankIn / 8.0, blankIn - MIN_BACK_PORCH));
    double       backPorchIn   = blankIn - frontPorchIn;

    if (blankOut + fifoMargin >= blankIn + fabs(drift)) { // Overflow and underflow can be avoided
        const double maxHeadRoom = (blankOut + fifoMargin) - (blankIn - fabs(drift));

        if (maxHeadRoom < headRoom * 2.0) {
            headRoom = (int)(maxHeadRoom / 2.0);
        }
        if (frontPorchOut + fifoMargin - headRoom < frontPorchIn - min(drift, 0.0)) { // Overflow
            frontPorchIn = max(MIN_FRONT_PORCH, frontPorchOut + fifoMargin + min(drift, 0.0) - headRoom);
            backPorchIn  = blankIn - frontPorchIn;
        }
        if (backPorchOut - headRoom < backPorchIn + max(drift, 0.0)) { // Underflow
            backPorchIn = max(MIN_BACK_PORCH, backPorchOut - max(drift, 0.0) - headRoom);
        }
    } else if (drift < 0) { // Delay the overflow as long as possible
        backPorchIn = min(backPorchOut - 1, blankIn - MIN_FRONT_PORCH);
    } else { // Delay the underflow as long as possible
        frontPorchIn = min(frontPorchOut + fifoMargin - 1, blankIn - MIN_BACK_PORCH);
        backPorchIn  = blankIn - frontPorchIn;
    }
    return (int)backPorchIn;
}

static void calculateBlanking(const xbox_video_mode* mode, const TVStandard* standard, Timing* timing) {
    const int center = is625Lines(standard) ? 167 : 140;
    double    scale;

    timing->outputLineBlank  = 2 * (int)(standard->imageCenter / (2 * standard->linePeriod) * timing->outputClocks + 0.5) - mode->xres + 15;
    timing->outputFieldBlank = (int)(center - (timing->outputActiveLines / 2.0) + 0.5);

    scale                    = calculateVerticalScale(mode, standard, timing);
    timing->inputFieldBlank  = (int)((timing->outputFieldBlank - 1) * scale);
    timing->inputLineBlank   = calculateInputLineBlank(mode, standard, timing, scale);
}

static void setTimingRegisters(uint8_t* regs, const xbox_video_mode* mode, const TVStandard* standard, const Timing* timing) {
    // TODO: Absolutely not sure about other modes than plain NTSC / PAL
    const uint32_t outputActiveLines = timing->outputActiveLines + (is625Lines(standard) ? 2 : 1);
    const uint32_t activePixels      = mode->xres + 5;

    regs[ADR(CONEXANT_INPUT_CLOCKS)] = timing->inputClocks;
    setBits(regs, CONEXANT_INPUT_CLOCKS_HIGH_BITS, 0x07, timing->inputClocks >> 8);
    regs[ADR(CONEXANT_OUTPUT_CLOCKS)] = timing->outputClocks;
    setBits(regs, CONEXANT_OUTPUT_HIGH_BITS, 0x0f, timing->outputClocks >> 8);
    regs[ADR(CONEXANT_INPUT_LINES)] = timing->inputLines;
    setBits(regs, CONEXANT_INPUT_LINES_HIGH_BITS, 0x03, timing->inputLines >> 8);
    setBits(regs, CONEXANT_HIGHEST_BITS, 0x02, timing->inputLines >> 9);
    regs[ADR(CONEXANT_OUTPUT_ACTIVE_LINES)] = outputActiveLines;
    setBits(regs, CONEXANT_OUTPUT_HIGH_BITS, 0x80, outputActiveLines >> 1);
    regs[ADR(CONEXANT_ACTIVE_PIXELS)] = activePixels;
    setBits(regs, CONEXANT_OUTPUT_HIGH_BITS, 0x70, activePixels >> 4);
    regs[ADR(CONEXANT_INPUT_ACTIVE_LINES)] = mode->yres;
    setBits(regs, CONEXANT_INPUT_LINES_HIGH_BITS, 0x0c, mode->yres >> 6);
    regs[ADR(CONEXANT_INPUT_LINE_BLANK)] = timing->inputLineBlank;
    setBits(regs, CONEXANT_INPUT_CLOCKS_HIGH_BITS, 0x08, timing->inputLineBlank >> 5);
    setBits(regs, CONEXANT_HIGHEST_BITS, 0x01, timing->inputLineBlank >> 9);
    regs[ADR(CONEXANT_OUTPUT_LINE_BLANK)] = timing->outputLineBlank;
    setBits(regs, CONEXANT_VERTICAL_SCALE_HIGH_BITS, 0xc0, timing->outputLineBlank >> 2);
    regs[ADR(CONEXANT_VERTICAL_SCALE)] = timing->verticalScale;
    setBits(regs, CONEXANT_VERTICAL_SCALE_HIGH_BITS, 0x3f, timing->verticalScale >> 8);
    regs[ADR(CONEXANT_OUTPUT_FIELD_BLANK)] = timing->outputFieldBlank;
    regs[ADR(CONEXANT_INPUT_FIELD_BLANK)]  = timing->inputFieldBlank;
}

// What depends on the clock of the encoder: colors (burst and subcarrier), sync and widescreen signaling (WSS)
static void setClockRegisters(uint8_t* regs, const TVStandard* standard, const Timing* timing) {
    const uint32_t pll        = (int)(6.0 * ((double)timing->outputClocks / standard->linePeriod) * timing->clockRatio * 0x10000 / PLL_BASE + 0.5);
    const double   frequency  = ((double)(pll >> 16) + (double)(pll & 0xffff) / 65536.0) / (6 * timing->clockRatio / PLL_BASE);
    const uint32_t burstStart = standard->burstStart * frequency + 0.5;
    const uint32_t burstEnd   = max((uint32_t)(standard->burstEnd * frequency + 0.5), 128) - 128;
    const uint32_t subcarrier = (uint32_t)((65536.0 * 65536.0) * (standard->burstFrequency * standard->linePeriod / (double)timing->outputClocks) + 0.5);
    const double   wssPeriod  = (standard->mode & PAL_MD) ? 0.0000002 : 0.000002234;
    const uint32_t wss        = (uint32_t)(1048576.0 / (wssPeriod * frequency) + 0.5);

    setBits(regs, CONEXANT_PLL, 0x3f, pll >> 16);
    regs[ADR(CONEXANT_PLL_FRACTION + 2)] = pll >> 8;
    regs[ADR(CONEXANT_PLL_FRACTION)]     = pll;
    setBits(regs, CONEXANT_HIGHEST_BITS, PLL_32CLK, timing->clockRatio > 1.1 ? PLL_32CLK : 0);

    regs[ADR(CONEXANT_BURST_START)] = burstStart;
    setBits(regs, CONEXANT_HIGHEST_BITS, 0x04, burstStart >> 6);
    regs[ADR(CONEXANT_BURST_END)] = burstEnd;
    setBits(regs, CONEXANT_HIGHEST_BITS, 0x08, burstEnd >> 5);
    regs[ADR(CONEXANT_HSYNC_WIDTH)]    = (uint32_t)(standard->hsyncWidth * frequency + 0.5);

    regs[ADR(CONEXANT_SUBCARRIER)]     = subcarrier;
    regs[ADR(CONEXANT_SUBCARRIER + 2)] = subcarrier >> 8;
    regs[ADR(CONEXANT_SUBCARRIER + 4)] = subcarrier >> 16;
    regs[ADR(CONEXANT_SUBCARRIER + 6)] = subcarrier >> 24;

    regs[ADR(CONEXANT_WSS_CLOCK)]      = wss;
    regs[ADR(CONEXANT_WSS_CLOCK + 2)]  = wss >> 8;
    regs[ADR(CONEXANT_WSS_CLOCK + 4)]  = (wss >> 16) & 0xf;
}

static void setOutputRegisters(uint8_t* regs, xbox_av_type avType) {
    regs[ADR(CONEXANT_INPUT_MODE)] = IN_MODE_RGB;

    switch (avType) {
    case AV_COMPOSITE:
    case AV_SVIDEO:
        regs[ADR(CONEXANT_INPUT_MODE)]     = IN_MODE_YUV;
        regs[ADR(CONEXANT_TIMING_RESET)]   = FLD_MODE | EACTIVE | EN_REG_RD;
        regs[ADR(CONEXANT_BRIGHTNESS)]     = 0x00;
        regs[ADR(CONEXANT_SYNC_LEVEL)]     = 0xe5;
        regs[ADR(CONEXANT_BURST_LEVEL)]    = 0x74;
        regs[ADR(CONEXANT_DACS)]           = SLAVER | DACDISC;
        regs[ADR(CONEXANT_OUTPUT_ROUTING)] = OUT_MUX(1, 2, 1, 0);
        regs[ADR(CONEXANT_OUTPUT_MODE)]    = OUT_MODE_CVBS;
        break;
    case AV_SCART_RGB:
        regs[ADR(CONEXANT_TIMING_RESET)]   = FLD_MODE | EACTIVE | EN_SCART | EN_REG_RD;
        regs[ADR(CONEXANT_BRIGHTNESS)]     = 0xff;
        regs[ADR(CONEXANT_SYNC_LEVEL)]     = 0xe7;
        regs[ADR(CONEXANT_BURST_LEVEL)]    = 0x77;
        regs[ADR(CONEXANT_DACS)]           = SLAVER; // All DACs are on
        regs[ADR(CONEXANT_OUTPUT_ROUTING)] = OUT_MUX(1, 0, 2, 3);
        regs[ADR(CONEXANT_OUTPUT_MODE)]    = OUT_MODE_COMPONENTS;
        break;
    default:
        break;
    }
}

bool conexant_calc_mode(const xbox_video_mode* mode, struct riva_regs* riva_out) {
    const TVStandard* standard = &standards[mode->tv_encoding];
    Timing            timing;
    uint8_t*          regs;

    if (findTiming(mode, standard, &timing) == false) {
        return false;
    }
    calculateBlanking(mode, standard, &timing);

    regs = malloc(REGISTER_COUNT);
    if (regs == NULL) {
        return false;
    }
    memcpy(regs, defaultRegisters, REGISTER_COUNT);
    regs[ADR(CONEXANT_INPUT_OPTIONS)] = 0x28; // DRVS = 1, IN_MODE[3] = 1
    setBits(regs, CONEXANT_TV_STANDARD, PAL_MD | SETUP | LINES_625 | VSYNC_DUR, standard->mode);
    setTimingRegisters(regs, mode, standard, &timing);
    setClockRegisters(regs, standard, &timing);
    setOutputRegisters(regs, mode->av_type);
    riva_out->encoder_regs   = regs;

    // What the GPU has to send
    riva_out->ext.vtotal     = timing.inputLines - 1;
    riva_out->ext.vsyncstart = timing.inputLines - timing.inputFieldBlank + 1;
    riva_out->ext.htotal     = timing.inputClocks - 1;
    riva_out->ext.hsyncstart = timing.inputClocks - timing.inputLineBlank - 7;
    return true;
}
