// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * cromString.c
 *
 *  Created on: Aug 8, 2016
 *      Author: cromwelldev
 */

#include "cromString.h"
#include "BootVideo.h"
#include "stdio.h"
#include "video.h"

#define MAX_LENGTH 1024 // Of a whole text. Nothing checks it.

int printk(const char* format, ...) {
    char    text[MAX_LENGTH];
    int     length;
    va_list args;

    va_start(args, format);
    length = vsprintf(text, format, args);
    va_end(args);

    BootVideoChunkedPrint(text);
    return length;
}

// The line break is printed too, it depends on the size of the letters
static char* findNextLine(char* text) {
    while (*text != '\0') {
        if (*text++ == '\n') {
            break;
        }
    }
    return text;
}

// x is the middle of each line. Returns where the next text goes.
static uint32_t printCentered(int x, int y, char* text) {
    VIDEO_CURSOR_POSY = y;

    while (*text != '\0') {
        char*      nextLine       = findNextLine(text);
        const char firstCharacter = *nextLine;

        *nextLine                 = '\0'; // Only this line
        VIDEO_CURSOR_POSX         = x - BootVideoGetStringTotalWidth(text) / 2;
        BootVideoChunkedPrint(text);
        *nextLine = firstCharacter;
        text      = nextLine;
    }
    return VIDEO_CURSOR_POSY;
}

uint32_t centerPrintK(int x, int y, const char* format, ...) {
    char    text[MAX_LENGTH];
    va_list args;

    va_start(args, format);
    vsprintf(text, format, args);
    va_end(args);
    return printCentered(x, y, text);
}

uint32_t centerScreenPrintk(int y, const char* format, ...) {
    char    text[MAX_LENGTH];
    va_list args;

    va_start(args, format);
    vsprintf(text, format, args);
    va_end(args);
    return printCentered(vmode.width / 2, y, text);
}

void centerScreenPrintTwoColors(const char* first, uint32_t firstColor, const char* second, uint32_t secondColor) {
    VIDEO_CURSOR_POSX = (vmode.width - BootVideoGetStringTotalWidth(first) - BootVideoGetStringTotalWidth(second)) / 2;
    VIDEO_ATTR        = firstColor;
    printk("%s", first);
    VIDEO_ATTR = secondColor;
    printk("%s\n", second);
}
