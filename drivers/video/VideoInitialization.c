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
    switch (VIDEO_AV_MODE) {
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
#define OUTPUT_VERTICAL   0x800
#define OUTPUT_HORIZONTAL 0x820

static void setOutputTiming(uint32_t direction, int size, int total, int syncStart, int syncWidth) {
    const uint32_t base = GPU_PRAMDAC + direction;

    gpuWrite(base + 0x00, size - 1); // End of the picture
    gpuWrite(base + 0x04, total);
    gpuWrite(base + 0x08, size - 1); // End of what the CRTC sends
    gpuWrite(base + 0x14, 0);        // Start of the valid part
    gpuWrite(base + 0x0c, syncStart);
    gpuWrite(base + 0x10, syncStart + syncWidth);
    gpuWrite(base + 0x18, size - 1); // End of the valid part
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

    crtcWrite(0x04, syncStart);
    crtcWriteBits(0x05, 0x9f, moveBit(blankEnd, 5, 7) | (syncEnd & 0x1f));
    crtcWrite(0x00, total);
    crtcWriteBits(0x03, 0x1f, blankEnd);

    crtcWriteBits(0x17, 0x80, 0x00); // Stops the sync signals
    crtcWrite(0x01, displayEnd);
    crtcWrite(0x02, displayEnd); // Start of the blank part
    crtcWriteBits(0x17, 0x80, 0x80);

    crtcWriteBits(0x19, 0xe0, lineLength >> 3); // Bits 8 to 10
    crtcWrite(0x13, lineLength);

    crtcWrite(0x1a, mode->width < 1280 ? 0x04 : 0x00); // CRTC_REPAINT1
    crtcWriteBits(0x2d, 0x1f, moveBit(total, 8, 0));
}

static void setVerticalCRTCTiming(const GPUMode* mode) {
    const int total       = mode->verticalTotal;
    const int displayEnd  = mode->height - 1;
    const int blankStart  = displayEnd;
    const int syncStart   = mode->vsyncStart;
    const int lineCompare = 0x3ff; // For a split screen, this turns it off

    crtcWrite(0x07, moveBit(total, 8, 0) | moveBit(displayEnd, 8, 1) | moveBit(syncStart, 8, 2) | moveBit(blankStart, 8, 3) |
                        moveBit(lineCompare, 8, 4) | moveBit(total, 9, 5) | moveBit(displayEnd, 9, 6) | moveBit(syncStart, 9, 7));
    crtcWrite(0x10, syncStart);
    crtcWrite(0x06, total);
    crtcWriteBits(0x16, 0x7f, total); // End of the blank part
    crtcWrite(0x12, displayEnd);
    crtcWriteBits(0x09, 0x60, moveBit(blankStart, 9, 5) | moveBit(lineCompare, 9, 6));
    crtcWrite(0x15, blankStart);
    crtcWrite(0x18, lineCompare & 0xff);
}

void setGPUMode(const GPUMode* mode) {
    const int horizontalBlankEnd = mode->horizontalTotal / 8 - 1;

    setOutputTiming(OUTPUT_HORIZONTAL, mode->width, mode->horizontalTotal, mode->hsyncStart, mode->hsyncWidth);
    setOutputTiming(OUTPUT_VERTICAL, mode->height, mode->verticalTotal, mode->vsyncStart, mode->vsyncWidth);
    setHorizontalCRTCTiming(mode);
    setVerticalCRTCTiming(mode);

    // The highest bits of both directions
    crtcWrite(0x25, moveBit(mode->verticalTotal, 10, 0) | moveBit(mode->height - 1, 10, 1) | moveBit(mode->vsyncStart, 10, 2) |
                        moveBit(mode->height - 1, 10, 3) | moveBit(horizontalBlankEnd, 6, 4));
    crtcWrite(0x28, 0x80 | 3); // Output to the TV, 32 bits per pixel
}
