// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * video-related stuff
 * 2004-03-03  dmp@davidmpye.dyndns.org    Synced with kernel fb driver, added proper focus support etc
 * 2003-02-02  andy@warmcat.com      Major reshuffle, threw out tons of unnecessary init
                                     Made a good start on separating the video mode from the AV cable
                     Consolidated init tables into a big struct (see boot.h)
 * 2002-12-04  andy@warmcat.com  Video now working :-)
 */

#include "BootEEPROM.h"
#include "BootVideo.h"
#include "VideoInitialization.h"
#include "conexant.h"
#include "config.h"
#include "encoder.h"
#include "focus.h"
#include "gpu.h"
#include "i2c.h"
#include "ioports.h"
#include "lib/time/timeManagement.h"
#include "memory_layout.h"
#include "smc.h"
#include "string.h"
#include "video.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/modchip/xblastDebug.h"
#include "xblast/settings/xblastSettingsDefs.h"
#include "xcalibur.h"
#include <stdbool.h>
#include <stdlib.h>

// The encoder turns the picture of the GPU into the signal for the TV. Which one is used depends on the motherboard.

#define CONEXANT_FIRST_REGISTER 0x2E // Only the even ones exist
#define CONEXANT_RESET          0x6C
#define CONEXANT_AUTOCONFIG     0xB8
#define CONEXANT_OUTPUT         0xC4
#define CONEXANT_LEVELS         0xA8 // Of the output, also 0xAA and 0xAC. The picture is black when they are 0.

#define FOCUS_REGISTER_COUNT 0xC4

#define XCALIBUR_OUTPUT         0x00
#define XCALIBUR_DACS           0x04
#define XCALIBUR_REGISTER_COUNT 0x90

#define PORT_VIDEO_OUTPUT     0x80D3
#define VIDEO_OUTPUT_ENABLED  4 // Composite needs this
#define VIDEO_OUTPUT_DISABLED 5

static void DetectVideoEncoder(void) {
    if (I2CTransmitByteGetReturn(CONEXANT_ADDRESS, 0x00) != ERR_I2C_ERROR_BUS) {
        video_encoder = ENCODER_CONEXANT;
    } else if (I2CTransmitByteGetReturn(FOCUS_ADDRESS, 0x00) != ERR_I2C_ERROR_BUS) {
        video_encoder = ENCODER_FOCUS;
    } else {
        video_encoder = ENCODER_XCALIBUR;
    }
}

const char* VideoEncoderName(void) {
    switch (video_encoder) {
    case ENCODER_CONEXANT:
        return "Conexant";
    case ENCODER_FOCUS:
        return "Focus";
    case ENCODER_XCALIBUR:
        return "Xcalibur";
    default:
        return "Unknown";
    }
}

const char* AvCableName(void) {
    switch (DetectAvType()) {
    case AV_SCART_RGB:
        return "RGB SCART";
    case AV_SVIDEO:
        return "SVideo";
    case AV_VGA_SOG:
        return "VGA SoG";
    case AV_HDTV:
        return "HDTV";
    case AV_COMPOSITE:
        return "Composite";
    case AV_VGA:
        return "VGA";
    default:
        return "Unknown";
    }
}

// ----------------------------------------------------------------------------
// Picking the video mode. These calculate the registers of the encoder too, and return if it supports the mode.

// Frosty's VGA mod plugs in as an HDTV cable
static bool isVGAModEnabled(void) {
    return LPCmodSettings.OSsettings.enableVGA;
}

static void setVideoMode(uint32_t width, uint32_t height, uint32_t margin) {
    vmode.width   = width;
    vmode.height  = height;
    vmode.xmargin = margin;
    vmode.ymargin = margin;
}

// PLL value of the encoder for a pixel clock: 6 is 13.5 MHz
static uint8_t getPLL(uint32_t kHz) {
    return (kHz * 6 + 13500 / 2) / 13500;
}

/* 60 Hz. The GPU registers take total - 1. The sync positions depend on the encoder. Unless noted, they are the ones of
 * the retail BIOS, as documented by the OXOS project (https://github.com/kooscode/oxos, GPLv2) */
// Width, height, then for the horizontal and vertical direction: total, start of the sync, width of the sync
static const GPUMode modes720p[] = {
    [ENCODER_CONEXANT] = {1280, 720, 1650 - 1, 1349, 80, 750 - 1, 724, 5},
    [ENCODER_FOCUS]    = {1280, 720, 1650 - 1, 1349, 80, 750 - 1, 722, 5},
    [ENCODER_XCALIBUR] = {1280, 720, 1650 - 1, 1389, 40, 750 - 1, 724, 5},
};
static const GPUMode modes480p[] = {
    [ENCODER_CONEXANT] = {720, 480, 858 - 1, 738, 32, 525 - 1, 489, 3}, // Not the retail values, but known to work
    [ENCODER_FOCUS]    = {720, 480, 858 - 1, 738, 32, 525 - 1, 489, 3}, // Same here
    [ENCODER_XCALIBUR] = {720, 480, 858 - 1, 761,  6, 525 - 1, 488, 5},
};

static bool prepareHDTV(xbox_hdtv_mode hdtvMode, GPUMode* gpuMode, struct riva_regs* registers) {
    const bool    is720p = hdtvMode == HDTV_720p;
    const uint8_t pll    = getPLL(is720p ? 74250 : 27027);

    *gpuMode             = is720p ? modes720p[video_encoder] : modes480p[video_encoder];
    setVideoMode(gpuMode->width, gpuMode->height, 0);

    // Make sure the GPU scans out progressive, whatever ran before us may have left interlace on
    crtcWrite(0x39, 0xff);

    if (is720p) {
        gpuWrite(GPU_PRAMDAC + 0x630, 0x3); // YUV output, HD variant

        // Display FIFO setup, 720p reads almost three times as much memory per second as 480p
        crtcWrite(0x1b, video_encoder == ENCODER_XCALIBUR ? 0x85 : 0x05);
        crtcWrite(0x20, 0x80);
    }

    switch (video_encoder) {
    case ENCODER_CONEXANT:
        return conexant_calc_hdtv_mode(hdtvMode, pll, &registers->encoder_regs);
    case ENCODER_FOCUS:
        return focus_calc_hdtv_mode(hdtvMode, pll, &registers->encoder_regs);
    default:
        return xcalibur_calc_hdtv_mode(hdtvMode, pll, &registers->encoder_regs);
    }
}

static bool prepareVGA(xbox_av_type avType, GPUMode* gpuMode, struct riva_regs* registers) {
    static const GPUMode mode800x600 = {800, 600, 1028, 900, 32, 630, 614, 3}; // 56 Hz, 35 kHz HSync

    *gpuMode                         = mode800x600;
    setVideoMode(gpuMode->width, gpuMode->height, 20);

    // No support for the other encoders yet
    return video_encoder == ENCODER_CONEXANT && conexant_calc_vga_mode(avType, getPLL(36000), &registers->encoder_regs);
}

static bool calculateSDTVMode(xbox_video_mode* mode, struct riva_regs* registers) {
    switch (video_encoder) {
    case ENCODER_CONEXANT:
        return conexant_calc_mode(mode, registers);
    case ENCODER_FOCUS:
        return focus_calc_mode(mode, registers);
    default:
        return xcalibur_calc_mode(mode, registers);
    }
}

// Composite, S-Video and SCART
static bool prepareSDTV(xbox_av_type avType, xbox_tv_encoding tvEncoding, GPUMode* gpuMode, struct riva_regs* registers) {
    static const struct {
        uint32_t width;
        uint32_t height;
        uint32_t margin;
    } modes[] = {
        [VIDEO_MODE_640x480]  = { 640, 480,  0},
        [VIDEO_MODE_640x576]  = { 640, 576, 40},
        [VIDEO_MODE_720x576]  = { 720, 576, 40},
        [VIDEO_MODE_800x600]  = { 800, 600, 20},
        [VIDEO_MODE_1024x576] = {1024, 576, 20},
    };
    // The Focus only shows a black screen in widescreen, and probably the Xcalibur too
    const bool      isWidescreen = (eeprom.VideoFlags[2] & EEPROM_VidScreenWidescreen) && video_encoder == ENCODER_CONEXANT;
    const int       index        = isWidescreen ? VIDEO_MODE_1024x576 : VIDEO_PREFERRED_MODE;
    // How much of the picture is outside of the screen. The values are from the small mode of nvtv.
    const bool      isPAL        = tvEncoding == TV_ENC_PALBDGHI;
    xbox_video_mode mode         = {
                .xres        = modes[index].width,
                .yres        = modes[index].height,
                .hoc         = isPAL ? 13.44 / 100 : 15.11 / 100,
                .voc         = isPAL ? 14.24 / 100 : 14.81 / 100,
                .av_type     = avType,
                .tv_encoding = tvEncoding,
    };

    debugSPIPrint(DEBUG_VIDEO_DRIVER, "Screen format set to %s\n", isWidescreen ? "16:9" : "4:3");
    setVideoMode(modes[index].width, modes[index].height, modes[index].margin);

    if (calculateSDTVMode(&mode, registers) == false) {
        return false;
    }
    gpuMode->width           = modes[index].width;
    gpuMode->height          = modes[index].height;
    gpuMode->horizontalTotal = registers->ext.htotal;
    gpuMode->hsyncStart      = registers->ext.hsyncstart;
    gpuMode->hsyncWidth      = 32;
    gpuMode->verticalTotal   = registers->ext.vtotal;
    gpuMode->vsyncStart      = registers->ext.vsyncstart;
    gpuMode->vsyncWidth      = 3;
    return true;
}

// ----------------------------------------------------------------------------
// Loading the registers into the encoder

static void loadConexant(const uint8_t* registers, bool isHDTV) {
    uint8_t value;

    for (int i = CONEXANT_FIRST_REGISTER; i < 0x100; i += 2) {
        value = registers[(i - CONEXANT_FIRST_REGISTER) / 2];
        if (i == CONEXANT_RESET) {
            value &= ~0x80;
        } else if (i == CONEXANT_OUTPUT) {
            value &= ~0x01;
        }
        if (i != CONEXANT_AUTOCONFIG) {
            I2CWriteBytetoRegister(CONEXANT_ADDRESS, i, value);
        }
        wait_us_blocking(500);
    }

    // Let the encoder clock settle before the timing reset (75 ms per datasheet table E-2)
    if (isHDTV) {
        wait_ms_blocking(75);
    }

    value = I2CTransmitByteGetReturn(CONEXANT_ADDRESS, CONEXANT_RESET);
    I2CWriteBytetoRegister(CONEXANT_ADDRESS, CONEXANT_RESET, value | 0x80);
    value = I2CTransmitByteGetReturn(CONEXANT_ADDRESS, CONEXANT_OUTPUT);
    I2CWriteBytetoRegister(CONEXANT_ADDRESS, CONEXANT_OUTPUT, value | 0x01);
}

static void loadFocus(const uint8_t* registers) {
    for (int i = 0; i < FOCUS_REGISTER_COUNT; i++) {
        I2CWriteBytetoRegister(FOCUS_ADDRESS, i, registers[i]);
        wait_us_blocking(500);
    }
}

// The tables with these registers are stored byte swapped
static void writeXcalibur(const uint32_t* registers, uint8_t index) {
    WriteToSMBus(XCALIBUR_ADDRESS, index, 4, __builtin_bswap32(registers[index]));
}

// Leaves the DACs off, enableOutput() turns them on
static void loadXcalibur(const uint32_t* registers, bool isHDTV) {
    uint32_t unused;

    ReadfromSMBus(XCALIBUR_ADDRESS, XCALIBUR_DACS, 4, &unused);
    WriteToSMBus(XCALIBUR_ADDRESS, XCALIBUR_DACS, 4, 0x0000000F); // All off
    ReadfromSMBus(XCALIBUR_ADDRESS, XCALIBUR_OUTPUT, 4, &unused);
    WriteToSMBus(XCALIBUR_ADDRESS, XCALIBUR_OUTPUT, 4, 0x00000000);

    for (int i = 1; i < XCALIBUR_REGISTER_COUNT; i++) {
        // The retail BIOS never writes 5 and 6 for HDTV, and the only values we have are from other modes
        if (i == XCALIBUR_DACS || (isHDTV && (i == 5 || i == 6))) {
            continue;
        }
        writeXcalibur(registers, i);
        wait_us_blocking(500);
    }
    writeXcalibur(registers, XCALIBUR_OUTPUT);
}

static void loadEncoder(const void* registers, bool isHDTV) {
    switch (video_encoder) {
    case ENCODER_CONEXANT:
        loadConexant(registers, isHDTV);
        break;
    case ENCODER_FOCUS:
        loadFocus(registers);
        break;
    case ENCODER_XCALIBUR:
        loadXcalibur(registers, isHDTV);
        break;
    }
}

// ----------------------------------------------------------------------------
// GPU. It isn't documented: what the registers without a comment do is unknown.

static void setupGPUOutput(bool isRGB) {
    gpuWrite(GPU_PRAMDAC + 0x884, 0x0);
    gpuWrite(GPU_PRAMDAC + 0x888, 0x0);
    gpuWrite(GPU_PRAMDAC + 0x88c, 0x10001000);
    gpuWrite(GPU_PRAMDAC + 0x890, 0x10000000);
    gpuWrite(GPU_PRAMDAC + 0x894, 0x10000000);
    gpuWrite(GPU_PRAMDAC + 0x898, 0x10000000);
    gpuWrite(GPU_PRAMDAC + 0x89c, 0x10000000);
    gpuWrite(GPU_PRAMDAC + 0x880, video_encoder == ENCODER_XCALIBUR ? 0x21101100 : 0);

    // RGB or YUV
    gpuWrite(GPU_PRAMDAC + 0x630, isRGB ? 0x0 : 0x2);
    gpuWrite(GPU_PRAMDAC + 0x84c, isRGB ? 0x0 : 0x00801080);
    gpuWrite(GPU_PRAMDAC + 0x8c4, isRGB ? 0x0 : 0x40801080);

    crtcWrite(0x14, 0x00);
    crtcWrite(0x17, 0xe3); // CRTC mode register
    crtcWrite(0x19, 0x10);
    crtcWrite(0x1b, 0x05); // arbitration0
    crtcWrite(0x22, 0xff);
    crtcWrite(0x33, 0x11);
}

static void writeSequencer(uint8_t index, uint8_t value) {
    gpuWrite8(GPU_PVIO + 0x3C4, index);
    gpuWrite8(GPU_PVIO + 0x3C5, value);
}

// The standard VGA registers, for 32 bits per pixel
static void setupVGARegisters(void) {
    static const uint8_t sequencer[] = {0x03, 0x21, 0x0f, 0x00, 0x06}; // The screen is off
    static const uint8_t graphics[]  = {0x00, 0x00, 0x00, 0x00, 0x00, 0x40, 0x05, 0x0f, 0xff};
    static const uint8_t attribute[] = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a,
                                        0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x01, 0x4a, 0x0f, 0x00, 0x00};

    // No palette. After this read, the attribute controller expects an index first.
    gpuRead8(GPU_PCIO + 0x3DA);
    gpuWrite8(GPU_PCIO + 0x3C0, 0x20);

    crtcWrite(0x44, 0x03);
    for (int i = 0; i < sizeof(sequencer); i++) {
        writeSequencer(i, sequencer[i]);
    }
    for (int i = 0; i < sizeof(graphics); i++) {
        gpuWrite8(GPU_PVIO + 0x3CE, i);
        gpuWrite8(GPU_PVIO + 0x3CF, graphics[i]);
    }
    crtcWrite(0x44, 0x00);
    for (int i = 0; i < sizeof(attribute); i++) { // The index and the value have the same address
        gpuWrite8(GPU_PCIO + 0x3C0, i);
        gpuWrite8(GPU_PCIO + 0x3C0, attribute[i]);
    }
}

static void enableVerticalInterrupt(uint32_t block) {
    gpuWrite(block + 0x140, 1);
    gpuWrite(block + 0x100, 1);
    gpuWrite(block + 0x140, 1);
}

// ----------------------------------------------------------------------------

static void setConexantLevels(uint8_t first, uint8_t second, uint8_t third) {
    I2CWriteBytetoRegister(CONEXANT_ADDRESS, CONEXANT_LEVELS, first);
    I2CWriteBytetoRegister(CONEXANT_ADDRESS, CONEXANT_LEVELS + 2, second);
    I2CWriteBytetoRegister(CONEXANT_ADDRESS, CONEXANT_LEVELS + 4, third);
}

static void enableOutput(const void* registers, bool isSupported, bool is720p) {
    uint8_t value;

    if (video_encoder == ENCODER_CONEXANT) {
        setConexantLevels(0, 0, 0);
    }

    writeSequencer(0x01, 0x01); // The GPU turns the screen back on

    switch (video_encoder) {
    case ENCODER_CONEXANT:
        setConexantLevels(0x81, 0x49, 0x8C);
        break;
    case ENCODER_FOCUS:
        value = I2CTransmitByteGetReturn(FOCUS_ADDRESS, 0x0c) & ~0x01;
        if (is720p) {
            value &= ~0x02; // The PLL runs straight from the 27 MHz clock, without the NCO
        }
        I2CWriteBytetoRegister(FOCUS_ADDRESS, 0x0c, value);
        value = I2CTransmitByteGetReturn(FOCUS_ADDRESS, 0x0d);
        I2CWriteBytetoRegister(FOCUS_ADDRESS, 0x0d, value);
        break;
    case ENCODER_XCALIBUR:
        // Give the encoder three frames to settle before turning the DACs on
        if (isSupported) {
            wait_ms_blocking(60);
            writeXcalibur(registers, XCALIBUR_DACS);
        }
        break;
    }
}

void initVideo(void) {
    const xbox_tv_encoding tvEncoding = DetectVideoStd();
    struct riva_regs       registers  = {.encoder_regs = NULL};
    GPUMode                gpuMode;
    bool                   isSupported;

    DetectVideoEncoder();
    if (isFrostySupport() == false) {
        LPCmodSettings.OSsettings.enableVGA = 0;
    }
    VIDEO_AV_MODE             = smcRead(SMC_REG_AV_PACK);

    const xbox_av_type avType = DetectAvType();
    const bool         isHDTV = avType == AV_HDTV;
    const bool         isVGA  = avType == AV_VGA || avType == AV_VGA_SOG;
    const bool         isRGB  = (avType == AV_SCART_RGB || isVGA || (isHDTV && isVGAModEnabled())) && video_encoder != ENCODER_XCALIBUR;
    // When it is enabled in the EEPROM. Frosty's VGA mod is 480p only.
    const bool         is720p = isHDTV && (eeprom.VideoFlags[2] & EEPROM_VidResolutionEnable720p) && !isVGAModEnabled();

    debugSPIPrint(DEBUG_VIDEO_DRIVER, "Detected Video Standard: %s\n", tvEncoding == TV_ENC_NTSC ? "NTSC" : "PAL");
    debugSPIPrint(DEBUG_VIDEO_DRIVER, "Detected Video Encoder: %s\n", VideoEncoderName());
    debugSPIPrint(DEBUG_VIDEO_DRIVER, "Detected Video Cable: %s\n", AvCableName());

    gpuWrite(GPU_PCRTC + 0x800, FB_START & 0x0FFFFFFF);
    crtcWrite(0x1f, 0x57); // Unlocks the registers that aren't standard VGA
    gpuWrite(GPU_PCRTC + 0x800, FB_START);
    IoOutputByte(PORT_VIDEO_OUTPUT, VIDEO_OUTPUT_DISABLED);
    setupGPUOutput(isRGB);

    if (isHDTV) {
        isSupported = prepareHDTV(is720p ? HDTV_720p : HDTV_480p, &gpuMode, &registers);
    } else if (isVGA) {
        isSupported = prepareVGA(avType, &gpuMode, &registers);
    } else {
        isSupported = prepareSDTV(avType, tvEncoding, &gpuMode, &registers);
    }
    if (isSupported) {
        setGPUMode(&gpuMode);
        loadEncoder(registers.encoder_regs, isHDTV);
    }

    setupVGARegisters();
    IoOutputByte(0x80D8, 4); // The Linux kernel writes these two as well, what they do is unknown
    IoOutputByte(0x80D6, 5);
    enableVerticalInterrupt(GPU_PCRTC);
    enableVerticalInterrupt(GPU_PMC);
    gpuWrite(GPU_PCRTC + 0x8000, FB_START);
    gpuWrite(GPU_PMC + 0x8000, FB_START);
    IoOutputByte(PORT_VIDEO_OUTPUT, VIDEO_OUTPUT_ENABLED);

    enableOutput(registers.encoder_regs, isSupported, is720p);
    free(registers.encoder_regs);
}
