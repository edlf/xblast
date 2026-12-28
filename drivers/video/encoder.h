// SPDX-License-Identifier: GPL-2.0-only

/*
 * linux/drivers/video/riva/encoder.h - Xbox driver for encoder chip
 *
 * Maintainer: Oliver Schwartz <Oliver.Schwartz@gmx.de>
 *
 * Contributors:
 *
 * Known bugs and issues:
 *
 *      none
 */

#ifndef encoder_h
#define encoder_h

#include "VideoInitialization.h"
#include <stdint.h>

typedef struct _xbox_video_mode {
    int              xres;
    int              yres;
    double           hoc;
    double           voc;
    xbox_av_type     av_type;
    xbox_tv_encoding tv_encoding;
} xbox_video_mode;

typedef struct _riva_hw_state {
    int32_t vtotal;
    int32_t vsyncstart;
    int32_t htotal;
    int32_t hsyncstart;
} RIVA_HW_STATE;

struct riva_regs {
    RIVA_HW_STATE ext;
    void*         encoder_regs;
};

enum {
    ENCODER_CONEXANT,
    ENCODER_FOCUS,
    ENCODER_XCALIBUR
};

#endif
