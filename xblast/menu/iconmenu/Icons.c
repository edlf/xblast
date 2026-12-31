// SPDX-License-Identifier: GPL-2.0-or-later

#include "Icons.h"
#include "BootVideo.h"
#include "Theme.h"
#include "defaulticons.h"
#include "video.h"

// 0 if it's transparent
static uint32_t getIconColor(char symbol) {
    if (symbol == ICON_SELECTED_SYMBOL) {
        return getTheme()->selected;
    }
    for (int i = 0; i < sizeof(defaultIconColors) / sizeof(defaultIconColors[0]); i++) {
        if (defaultIconColors[i].symbol == symbol) {
            return defaultIconColors[i].color;
        }
    }
    return 0;
}

static uint32_t mixColors(uint8_t front, uint8_t back, uint8_t opacity) {
    return (front * opacity + back * (255 - opacity)) >> 8;
}

void drawIcon(IconPicture picture, int left, int top, uint8_t opacity) {
    const uint32_t background = getTheme()->background;
    uint32_t*      line       = getPixel(left, top);

    for (int y = 0; y < ICON_HEIGHT; y++) {
        const char* symbols = defaultIcons[picture][y * DEFAULT_ICON_SIZE / ICON_HEIGHT];

        for (int x = 0; x < ICON_WIDTH; x++) {
            const uint32_t color = getIconColor(symbols[x * DEFAULT_ICON_SIZE / ICON_WIDTH]);

            if (color != 0) {
                line[x] = 0xff000000 |
                          mixColors(color >> 16, background >> 16, opacity) << 16 |
                          mixColors(color >> 8, background >> 8, opacity) << 8 |
                          mixColors(color, background, opacity);
            }
        }
        line += vmode.width;
    }
}
