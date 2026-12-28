// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _BootVideo_H_
#define _BootVideo_H_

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
extern uint8_t            VIDEO_AV_MODE;

// Where and how text is printed. The position is in pixels.
extern volatile uint32_t  VIDEO_CURSOR_POSX;
extern volatile uint32_t  VIDEO_CURSOR_POSY;
extern volatile uint32_t  VIDEO_ATTR; // One of the colors below

// For text and progress bars: 0xff, then red, green and blue
#define COLOR_WHITE         0xffffffff
#define COLOR_LIGHT_GRAY    0xffd8d8d8
#define COLOR_GRAY          0xffc8c8c8
#define COLOR_DARK_GRAY     0xffa0a0a0
#define COLOR_YELLOW        0xffffef37 // Titles, and what's selected
#define COLOR_BRIGHT_YELLOW 0xffffff00
#define COLOR_DARK_YELLOW   0xffc8c800 // Values, next to a gray label
#define COLOR_ORANGE        0xffff9f00
#define COLOR_RED           0xffff0000
#define COLOR_LIGHT_RED     0xffff1515 // Questions and warnings, which are in big letters
#define COLOR_GREEN         0xff00ff00
#define COLOR_BLUE          0xff3080ff
#define COLOR_PURPLE        0xffff00ff
#define COLOR_BLACK         0xff000000
#define COLOR_SCROLL_TRACK  0xff506070         // Visible on both backgrounds, darker than what moves on it
#define COLOR_BORDER        COLOR_SCROLL_TRACK // Around lists

#define COLOR_BACKGROUND_BLUE   0xff012f53
#define COLOR_BACKGROUND_PURPLE 0xff330155 // Only on the Pre-Edition

// In pixels, where new lines start after the margin of the video mode. Text must not be moved with spaces: they are wider
// in big letters. Clearing the screen sets the one of the pages.
#define PAGE_WIDTH       400 // Of most text, that's what is in the center. Longer lines continue on the right.
#define PAGE_MARGIN      ((vmode.width - PAGE_WIDTH) / 2 - vmode.xmargin)
#define MAIN_MENU_MARGIN 55
extern volatile uint32_t VIDEO_LEFT_MARGIN;

// Global for convenience.
extern uint8_t*          videosavepage;

// Sets up the GPU and the video encoder for the cable that is plugged in
void                     initVideo(void);

#endif // _BootVideo_H_
