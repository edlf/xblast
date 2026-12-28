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

xbox_tv_encoding DetectVideoStd(void) {
    xbox_tv_encoding videoStd;
    uint8_t          b = I2CTransmitByteGetReturn(EEPROM_ADDRESS, 0x5A); // the eeprom defines the TV standard for the box
    if (b == 0x40) {
        videoStd = TV_ENC_NTSC;
    } else {
        videoStd = TV_ENC_PALBDGHI;
    }

    return videoStd;
}

xbox_av_type DetectAvType(void) {
    xbox_av_type avType;

    switch (VIDEO_AV_MODE) {
    case 0:
        avType = AV_SCART_RGB;
        break; // mode 1+2+3
    case 1:
        avType = AV_HDTV;
        break; // mode 2+3
    case 2:
        avType = AV_VGA_SOG;
        break; // mode 1+3
    case 4:
        avType = AV_SVIDEO;
        break; // mode 1+2  AKA PAL Stereo
    case 6:
        avType = AV_COMPOSITE;
        break; // mode 1   AKA NTSC Stereo
    case 7:
        avType = AV_VGA;
        break; // mode 0
    default:
        avType = AV_COMPOSITE;
        break; // mode 3, mode 2
    }

    return avType;
}

void setGPUMode(const GPUMode* mode) {
    uint8_t  b;
    uint32_t m;
    // NVHDISPEND
    gpuWrite(GPU_PRAMDAC + 0x820, mode->width - 1);
    // NVHTOTAL
    gpuWrite(GPU_PRAMDAC + 0x824, mode->horizontalTotal);
    // NVHCRTC
    gpuWrite(GPU_PRAMDAC + 0x828, mode->width - 1);
    // NVHVALIDSTART
    gpuWrite(GPU_PRAMDAC + 0x834, 0);
    // NVHSYNCSTART
    gpuWrite(GPU_PRAMDAC + 0x82c, mode->hsyncStart);
    // NVHSYNCEND
    gpuWrite(GPU_PRAMDAC + 0x830, mode->hsyncStart + mode->hsyncWidth);
    // NVHVALIDEND
    gpuWrite(GPU_PRAMDAC + 0x838, mode->width - 1);
    // CRTC_HSYNCSTART = h_total - 32 (heuristic)
    m = mode->horizontalTotal - 32;
    crtcWrite(4, m / 8);
    // CRTC_HSYNCEND = CRTC_HSYNCSTART + 16
    crtcWrite(5, (crtcRead(5) & 0xe0) | ((((m + 16) / 8) - 1) & 0x1f));
    // CRTC_HTOTAL = nvh_total (heuristic)
    crtcWrite(0, (mode->horizontalTotal / 8) - 5);
    // CRTC_HBLANKSTART = width
    crtcWrite(2, (mode->width / 8) - 1);
    // CRTC_HBLANKEND = CRTC_HTOTAL = nvh_total
    crtcWrite(3, (crtcRead(3) & 0xe0) | (((mode->horizontalTotal / 8) - 1) & 0x1f));
    crtcWrite(5, (crtcRead(5) & (~0x80)) | ((((mode->horizontalTotal / 8) - 1) & 0x20) << 2));
    // CRTC_HDISPEND
    crtcWrite(0x17, (crtcRead(0x17) & 0x7f));
    crtcWrite(1, (mode->width / 8) - 1);
    crtcWrite(2, (mode->width / 8) - 1);
    crtcWrite(0x17, (crtcRead(0x17) & 0x7f) | 0x80);
    // CRTC_LINESTRIDE = (xres / 8) * BYTES_PER_PIXEL
    m = (mode->width / 8) * BYTES_PER_PIXEL;
    crtcWrite(0x19, (crtcRead(0x19) & 0x1f) | ((m >> 3) & 0xe0));
    crtcWrite(0x13, (m & 0xff));
    // NVVDISPEND
    gpuWrite(GPU_PRAMDAC + 0x800, mode->height - 1);
    // NVVTOTAL
    gpuWrite(GPU_PRAMDAC + 0x804, mode->verticalTotal);
    // NVVCRTC
    gpuWrite(GPU_PRAMDAC + 0x808, mode->height - 1);
    // NVVVALIDSTART
    gpuWrite(GPU_PRAMDAC + 0x814, 0);
    // NVVSYNCSTART
    gpuWrite(GPU_PRAMDAC + 0x80c, mode->vsyncStart);
    // NVVSYNCEND
    gpuWrite(GPU_PRAMDAC + 0x810, mode->vsyncStart + mode->vsyncWidth);
    // NVVVALIDEND
    gpuWrite(GPU_PRAMDAC + 0x818, mode->height - 1);
    // CRTC_VSYNCSTART
    b = crtcRead(7) & 0x7b;
    crtcWrite(7, b | ((mode->vsyncStart >> 2) & 0x80) | ((mode->vsyncStart >> 6) & 0x04));
    crtcWrite(0x10, (mode->vsyncStart & 0xff));
    // CRTC_VTOTAL
    b = crtcRead(7) & 0xde;
    crtcWrite(7, b | ((mode->verticalTotal >> 4) & 0x20) | ((mode->verticalTotal >> 8) & 0x01));
    crtcWrite(6, (mode->verticalTotal & 0xff));
    // CRTC_VBLANKEND = CRTC_VTOTAL
    b = crtcRead(0x16) & 0x80;
    crtcWrite(0x16, b | (mode->verticalTotal & 0x7f));
    // CRTC_VDISPEND = yres
    b = crtcRead(7) & 0xbd;
    crtcWrite(7, b | (((mode->height - 1) >> 3) & 0x40) | (((mode->height - 1) >> 7) & 0x02));
    crtcWrite(0x12, ((mode->height - 1) & 0xff));
    // CRTC_VBLANKSTART
    b = crtcRead(9) & 0xdf;
    crtcWrite(9, b | (((mode->height - 1) >> 4) & 0x20));
    b = crtcRead(7) & 0xf7;
    crtcWrite(7, b | (((mode->height - 1) >> 5) & 0x08));
    crtcWrite(0x15, ((mode->height - 1) & 0xff));
    // CRTC_LINECOMP
    m = 0x3ff; // 0x3ff = disable
    b = crtcRead(7) & 0xef;
    crtcWrite(7, b | ((m >> 4) & 0x10));
    b = crtcRead(9) & 0xbf;
    crtcWrite(9, b | ((m >> 3) & 0x40));
    crtcWrite(0x18, (m & 0xff));
    // CRTC_REPAINT1
    if (mode->width < 1280) {
        b = 0x04;
    } else {
        b = 0x00;
    }
    crtcWrite(0x1a, b);
    // Overflow bits
    b = (((mode->horizontalTotal / 8 - 5) & 0x040) >> 2) | (((mode->height - 1) & 0x400) >> 7) | ((mode->vsyncStart & 0x400) >> 8) | (((mode->height - 1) & 0x400) >> 9) | ((mode->verticalTotal & 0x400) >> 10);
    crtcWrite(0x25, b);

    crtcWrite(0x28, 0x80 | 3); // Output to the TV, 32 bits per pixel

    b = crtcRead(0x2d) & 0xe0;
    if ((mode->horizontalTotal / 8 - 1) >= 260) {
        b |= 0x01;
    }
    crtcWrite(0x2d, b);
}
