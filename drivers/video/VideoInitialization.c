// SPDX-License-Identifier: GPL-2.0-or-later

/**
 * Common library functions for video initialization
 *
 * Oliver Schwartz, May 2003
 */

#include "VideoInitialization.h"
#include "BootVideo.h"
#include "gpu.h"
#include "i2c.h"
#include <boot.h>

#define BYTES_PER_PIXEL 4

#define EEPROM_VIDEO_STANDARD      0x5A // Its third byte
#define EEPROM_VIDEO_STANDARD_NTSC 0x40

xbox_tv_encoding detectVideoStandard(void) {
    const uint8_t standard = I2CTransmitByteGetReturn(EEPROM_ADDRESS, EEPROM_VIDEO_STANDARD);

    return standard == EEPROM_VIDEO_STANDARD_NTSC ? TV_ENC_NTSC : TV_ENC_PALBDGHI;
}

// The connector has three pins that tell what cable it is. Each one is a bit, which is 0 when the cable connects it.
xbox_av_type getAvType(void) {
    switch (avPack) {
    case 0:
        return AV_SCART_RGB;
    case 1:
        return AV_HDTV;
    case 2:
        return AV_VGA_SOG;
    case 4:
        return AV_SVIDEO;
    case 7:
        return AV_VGA;
    case 6:
    default: // Unknown, or no cable
        return AV_COMPOSITE;
    }
}

// ----------------------------------------------------------------------------
// The timing is set twice: at the output, and in the CRTC, which reads the picture from the memory

// The registers for the horizontal and the vertical direction are the same, at another offset
#define OUTPUT_VERTICAL   (GPU_PRAMDAC + 0x800)
#define OUTPUT_HORIZONTAL (GPU_PRAMDAC + 0x820)

#define OUTPUT_DISPLAY_END 0x00
#define OUTPUT_TOTAL       0x04
#define OUTPUT_CRTC_END    0x08 // End of what the CRTC sends
#define OUTPUT_SYNC_START  0x0C
#define OUTPUT_SYNC_END    0x10
#define OUTPUT_VALID_START 0x14
#define OUTPUT_VALID_END   0x18

static void setOutputTiming(uint32_t direction, int size, int total, int syncStart, int syncWidth) {
    gpuWrite(direction + OUTPUT_DISPLAY_END, size - 1);
    gpuWrite(direction + OUTPUT_TOTAL, total);
    gpuWrite(direction + OUTPUT_CRTC_END, size - 1);
    gpuWrite(direction + OUTPUT_VALID_START, 0);
    gpuWrite(direction + OUTPUT_SYNC_START, syncStart);
    gpuWrite(direction + OUTPUT_SYNC_END, syncStart + syncWidth);
    gpuWrite(direction + OUTPUT_VALID_END, size - 1);
}

// The CRTC registers have 8 bits. Bigger values have their other bits in registers that they share.
static uint8_t moveBit(int value, int from, int to) {
    return ((value >> from) & 1) << to;
}

// Changes only some bits of a register
static void crtcWriteBits(uint8_t index, uint8_t mask, uint8_t value) {
    crtcWrite(index, (crtcRead(index) & ~mask) | (value & mask));
}

static void setHorizontalCRTCTiming(const GPUMode* mode) {
    // In blocks of 8 pixels
    const int total      = mode->horizontalTotal / 8 - 5;
    const int displayEnd = mode->width / 8 - 1;
    const int blankEnd   = mode->horizontalTotal / 8 - 1;
    // The position of the sync is a heuristic, the output has the real one
    const int syncStart  = (mode->horizontalTotal - 32) / 8;
    const int syncEnd    = syncStart + 1;
    const int lineLength = mode->width / 8 * BYTES_PER_PIXEL; // In the memory

    crtcWrite(CRTC_HORIZONTAL_SYNC_START, syncStart);
    crtcWriteBits(CRTC_HORIZONTAL_SYNC_END, 0x9f, moveBit(blankEnd, 5, 7) | (syncEnd & 0x1f));
    crtcWrite(CRTC_HORIZONTAL_TOTAL, total);
    crtcWriteBits(CRTC_HORIZONTAL_BLANK_END, 0x1f, blankEnd);

    crtcWriteBits(CRTC_MODE, CRTC_MODE_SYNC_ON, 0);
    crtcWrite(CRTC_HORIZONTAL_DISPLAY_END, displayEnd);
    crtcWrite(CRTC_HORIZONTAL_BLANK_START, displayEnd);
    crtcWriteBits(CRTC_MODE, CRTC_MODE_SYNC_ON, CRTC_MODE_SYNC_ON);

    crtcWriteBits(CRTC_REPAINT_0, 0xe0, lineLength >> 3); // Bits 8 to 10
    crtcWrite(CRTC_LINE_LENGTH, lineLength);

    crtcWrite(CRTC_REPAINT_1, mode->width < 1280 ? 0x04 : 0x00);
    crtcWriteBits(CRTC_HORIZONTAL_HIGH_BITS, 0x1f, moveBit(total, 8, 0));
}

static void setVerticalCRTCTiming(const GPUMode* mode) {
    const int total       = mode->verticalTotal;
    const int displayEnd  = mode->height - 1;
    const int blankStart  = displayEnd;
    const int syncStart   = mode->vsyncStart;
    const int lineCompare = 0x3ff; // Turns it off

    crtcWrite(CRTC_VERTICAL_HIGH_BITS, moveBit(total, 8, 0) | moveBit(displayEnd, 8, 1) | moveBit(syncStart, 8, 2) | moveBit(blankStart, 8, 3) |
                                           moveBit(lineCompare, 8, 4) | moveBit(total, 9, 5) | moveBit(displayEnd, 9, 6) | moveBit(syncStart, 9, 7));
    crtcWrite(CRTC_VERTICAL_SYNC_START, syncStart);
    crtcWrite(CRTC_VERTICAL_TOTAL, total);
    crtcWriteBits(CRTC_VERTICAL_BLANK_END, 0x7f, total);
    crtcWrite(CRTC_VERTICAL_DISPLAY_END, displayEnd);
    crtcWriteBits(CRTC_CELL_HEIGHT, 0x60, moveBit(blankStart, 9, 5) | moveBit(lineCompare, 9, 6));
    crtcWrite(CRTC_VERTICAL_BLANK_START, blankStart);
    crtcWrite(CRTC_LINE_COMPARE, lineCompare & 0xff);
}

void setGPUMode(const GPUMode* mode) {
    const int horizontalBlankEnd = mode->horizontalTotal / 8 - 1;

    setOutputTiming(OUTPUT_HORIZONTAL, mode->width, mode->horizontalTotal, mode->hsyncStart, mode->hsyncWidth);
    setOutputTiming(OUTPUT_VERTICAL, mode->height, mode->verticalTotal, mode->vsyncStart, mode->vsyncWidth);
    setHorizontalCRTCTiming(mode);
    setVerticalCRTCTiming(mode);

    crtcWrite(CRTC_HIGHEST_BITS, moveBit(mode->verticalTotal, 10, 0) | moveBit(mode->height - 1, 10, 1) | moveBit(mode->vsyncStart, 10, 2) |
                                     moveBit(mode->height - 1, 10, 3) | moveBit(horizontalBlankEnd, 6, 4));
    crtcWrite(CRTC_PIXEL_FORMAT, 0x80 | 3); // Output to the TV, 32 bits per pixel
}
