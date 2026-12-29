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
#include "string.h"
#include "video.h"
#include <stddef.h>

int printk(const char* szFormat, ...) { // printk displays to video
    char     szBuffer[512 * 2];
    uint32_t wLength = 0;
    va_list  argList;
    va_start(argList, szFormat);
    wLength = (uint32_t)vsprintf(szBuffer, szFormat, argList);

    va_end(argList);

    szBuffer[sizeof(szBuffer) - 1] = 0;

    if (wLength > (sizeof(szBuffer) - 1)) {
        wLength = sizeof(szBuffer) - 1;
    }

    szBuffer[wLength] = '\0';

    BootVideoChunkedPrint(szBuffer);
    return wLength;
}


uint32_t centerPrintK(int XPos, int YPos, const char* szFormat, ...) {
#define SingleLineMaxLength 128
    char     szBuffer[512 * 2], singleLine[SingleLineMaxLength];
    uint8_t  singleLineLength;
    uint32_t wLength = 0, i = 0, startPos = 0;
    va_list  argList;
    va_start(argList, szFormat);
    wLength = (uint32_t)vsprintf(szBuffer, szFormat, argList);
    va_end(argList);

    szBuffer[sizeof(szBuffer) - 1] = 0;

    if (wLength > (sizeof(szBuffer) - 1)) {
        wLength = sizeof(szBuffer) - 1;
    }

    szBuffer[wLength] = '\0';

    VIDEO_CURSOR_POSY = YPos;

    while (i <= wLength) {
        if (i == startPos && szBuffer[i] == '\n') {
            BootVideoChunkedPrint("\n"); // Empty line
            startPos = i + 1;
        } else if ((i - startPos) > 0) {
            if (szBuffer[i] == '\n' || szBuffer[i] == '\0') {
                singleLineLength = i - startPos >= (SingleLineMaxLength - 1) ? (SingleLineMaxLength - 2) : i - startPos + 1;
                strncpy(singleLine, szBuffer + startPos, singleLineLength);
                singleLine[singleLineLength] = '\0';
                uint32_t offset              = (BootVideoGetStringTotalWidth(singleLine) / 2);
                VIDEO_CURSOR_POSX            = XPos - offset;
                BootVideoChunkedPrint(singleLine);
                startPos = i + 1;
            }
        }

        i++;
    }

    return VIDEO_CURSOR_POSY;
}

uint32_t centerScreenPrintk(int YPos, const char* szFormat, ...) {
    uint32_t value;
    char     temp[512 * 2];
    va_list  args;
    va_start(args, szFormat);
    vsprintf(temp, szFormat, args);
    va_end(args);
    value = centerPrintK(vmode.width / 2, YPos, "%s", temp);

    return value;
}

void centerScreenPrintTwoColors(const char* first, uint32_t firstColor, const char* second, uint32_t secondColor) {
    VIDEO_CURSOR_POSX = (vmode.width - BootVideoGetStringTotalWidth(first) - BootVideoGetStringTotalWidth(second)) / 2;
    VIDEO_ATTR        = firstColor;
    printk("%s", first);
    VIDEO_ATTR = secondColor;
    printk("%s\n", second);
}
