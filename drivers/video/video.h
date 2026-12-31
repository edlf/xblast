// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef video_h
#define video_h

#include <stdbool.h>
#include <stdint.h>

// Prints at the cursor, with the color of textColor. A \2 in the text switches between small and big letters.
void        BootVideoChunkedPrint(const char* text);
// In pixels
uint32_t    BootVideoGetStringTotalWidth(const char* text);
// Up to the line before endLine, or the end of the screen
void        BootVideoClearScreen(int startLine, int endLine);

// The address of a pixel in the video memory. The rest of its line comes after it.
uint32_t*   getPixel(uint32_t x, uint32_t y);

// In pixels, has to be inside of the screen
void        BootVideoFillRectangle(uint32_t left, uint32_t top, uint32_t width, uint32_t height, uint32_t color);

// Keeps a copy of the whole screen, to show it again later. There's only one copy.
void        initSavedScreen(void); // Once, after initHeap()
void        saveScreen(void);
void        restoreScreen(void);

// Helpers
const char* VideoEncoderName(void);
const char* AvCableName(void);

#endif /* #ifndef video_h */
