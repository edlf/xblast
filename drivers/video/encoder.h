/*
 * linux/drivers/video/riva/encoder.h - Xbox driver for encoder chip
 *
 * Maintainer: Oliver Schwartz <Oliver.Schwartz@gmx.de>
 *
 * Contributors:
 *
 * This file is subject to the terms and conditions of the GNU General Public
 * License.  See the file COPYING in the main directory of this archive
 * for more details.
 *
 * Known bugs and issues:
 *
 *      none
 */
#define NUM_CONEXANT_REGS 0x69

#define U032 long
#ifndef encoder_h
#define encoder_h

#include "VideoInitialization.h"
#include "boot.h"

typedef struct {
    double       m_dHzBurstFrequency;
    double       m_dSecBurstStart;
    double       m_dSecBurstEnd;
    double       m_dSecHsyncWidth;
    double       m_dSecHsyncPeriod;
    double       m_dSecActiveBegin;
    double       m_dSecImageCentre;
    double       m_dSecBlankBeginToHsync;
    unsigned int m_dwALO;
    double       m_TotalLinesOut;
    double       m_dSecHsyncToBlankEnd;
} conexant_video_parameter;

typedef struct _xbox_video_mode {
    int              xres;
    int              yres;
    double           hoc;
    double           voc;
    xbox_av_type     av_type;
    xbox_tv_encoding tv_encoding;
} xbox_video_mode;

typedef struct _riva_hw_state {
    U032 vtotal;
    U032 vsyncstart;
    U032 htotal;
    U032 hsyncstart;
} RIVA_HW_STATE;

struct riva_regs {
    RIVA_HW_STATE ext;
    void         *encoder_regs;
};

enum {
    ENCODER_CONEXANT,
    ENCODER_FOCUS,
    ENCODER_XCALIBUR
};

#endif
