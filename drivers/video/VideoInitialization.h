// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef VIDEOINITIALIZATION_H
#define VIDEOINITIALIZATION_H

#include <stdint.h>

typedef enum enumVideoStandards {
    TV_ENC_INVALID = -1,
    TV_ENC_NTSC    = 0,
    TV_ENC_NTSC60,
    TV_ENC_PALBDGHI,
    TV_ENC_PALN,
    TV_ENC_PALNC,
    TV_ENC_PALM,
    TV_ENC_PAL60
} xbox_tv_encoding;

typedef enum enumAvTypes {
    AV_INVALID = -1,
    AV_SCART_RGB,
    AV_SVIDEO,
    AV_VGA_SOG,
    AV_HDTV,
    AV_COMPOSITE,
    AV_VGA
} xbox_av_type;

typedef enum enumHdtvModes {
    HDTV_480p,
    HDTV_720p,
    HDTV_1080i
} xbox_hdtv_mode;

// In pixels and lines, without scaling
typedef struct {
    int32_t width;
    int32_t height;
    int32_t horizontalTotal;
    int32_t hsyncStart;
    int32_t hsyncWidth;
    int32_t verticalTotal;
    int32_t vsyncStart;
    int32_t vsyncWidth;
} GPUMode;

///////// VideoInitialization.c

xbox_tv_encoding DetectVideoStd(void);
xbox_av_type     DetectAvType(void);

void             setGPUMode(const GPUMode* mode);

#endif
