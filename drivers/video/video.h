// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef video_h
#define video_h

#include <stdbool.h>
#include <stdint.h>

#define ICON_WIDTH  64
#define ICON_HEIGHT 64

// In the order of defaulticons.h
typedef enum {
    ICON_LEFT_ARROW,
    ICON_RIGHT_ARROW,
    ICON_MENU,
    ICON_TSOP,
    ICON_BANK_256KB,
    ICON_BANK_512KB,
    ICON_BANK_1MB,
    ICON_COUNT
} IconPicture;

// Prints at the cursor, with the color of VIDEO_ATTR. A \2 in the text switches between small and big letters.
void        BootVideoChunkedPrint(const char* text);
// In pixels
uint32_t    BootVideoGetStringTotalWidth(const char* text);
// Up to the line before nEndLine, or the end of the screen
void        BootVideoClearScreen(int nStartLine, int nEndLine);

// In pixels, has to be inside of the screen
void        BootVideoFillRectangle(uint32_t left, uint32_t top, uint32_t width, uint32_t height, uint32_t color);

// Keeps a copy of the whole screen, to show it again later. There's only one copy.
// It's restored with the current background color.
void        initSavedScreen(void); // Once, after initHeap()
void        saveScreen(void);
void        restoreScreen(void);

// The background color of the settings, used from the next time that the screen is cleared or restored
void        BootVideoUpdateBackgroundColor(void);

// Opacity from 0 (invisible) to 255
void        BootVideoDrawIcon(IconPicture picture, int left, int top, uint8_t opacity);

// Helpers
const char* VideoEncoderName(void);
const char* AvCableName(void);

#endif /* #ifndef video_h */
