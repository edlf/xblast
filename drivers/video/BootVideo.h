// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _BootVideo_H_
#define _BootVideo_H_

#include "Theme.h"
#include <stdint.h>

// What a TV can show, one of these is VIDEO_PREFERRED_MODE. The encoder scales them.
enum {
    VIDEO_MODE_640x480 = 0,
    VIDEO_MODE_640x576,
    VIDEO_MODE_720x576,
    VIDEO_MODE_800x600,
    VIDEO_MODE_1024x576
};

// In pixels. The TV may not show what's in the margins.
typedef struct {
    uint32_t width;
    uint32_t height;
    uint32_t xmargin;
    uint32_t ymargin;
} VideoMode;

extern volatile VideoMode vmode; // The current one, initVideo() sets it
extern uint32_t           video_encoder;
extern uint8_t            avPack; // The cable that is plugged in, one of the values of SMC_REG_AV_PACK. 0xff is unknown.

// Where and how text is printed. The position is in pixels.
extern volatile uint32_t  textX;
extern volatile uint32_t  textY;
extern volatile uint32_t  textColor; // One of the colors of getTheme()

// Of progress bars: 0xff, then red, green and blue. They show what's being done, so they are the same in each theme.
#define COLOR_YELLOW 0xffffff00
#define COLOR_GREEN  0xff00ff00
#define COLOR_BLUE   0xff3080ff
#define COLOR_PURPLE 0xffff00ff

// In pixels, where new lines start after the margin of the video mode. Text must not be moved with spaces: they are wider
// in big letters. Clearing the screen sets the one of the pages.
#define PAGE_WIDTH       400 // Of most text, that's what is in the center. Longer lines continue on the right.
#define PAGE_MARGIN      ((vmode.width - PAGE_WIDTH) / 2 - vmode.xmargin)
#define MAIN_MENU_MARGIN 55
extern volatile uint32_t textLeftMargin;

// Sets up the GPU and the video encoder for the cable that is plugged in
void                     initVideo(void);

#endif // _BootVideo_H_
