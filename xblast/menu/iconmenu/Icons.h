// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _ICONS_H_
#define _ICONS_H_

#include <stdint.h>

#define ICON_WIDTH  64
#define ICON_HEIGHT 64

// In the order of defaulticons.h
typedef enum {
    ICON_MENU,
    ICON_TSOP,
    ICON_BANK_256KB,
    ICON_BANK_512KB,
    ICON_BANK_1MB,
    ICON_COUNT
} IconPicture;

// In pixels, has to be inside of the screen. Opacity from 0 (invisible) to 255.
void drawIcon(IconPicture picture, int left, int top, uint8_t opacity);

#endif // _ICONS_H_
