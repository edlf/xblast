// SPDX-License-Identifier: GPL-2.0-or-later

#include "ProgressBar.h"
#include "BootVideo.h"
#include "drivers/video/ScreenSaver.h"
#include "memory_layout.h"

// Where the bar ends on the screen
static int getEnd(int value, int maxVal) {
    return ((vmode.width - 105) >> 2) * value / maxVal * 4 + 50;
}

void DisplayProgressBar(int currentVal, int maxVal, uint32_t color) {
    DisplayTwoColorProgressBar(0, currentVal, maxVal, color, color);
}

void DisplayTwoColorProgressBar(int doneVal, int currentVal, int maxVal, uint32_t doneColor, uint32_t color) {
    int       x, y, l, w, h, m, doneEnd;
    uint32_t* fb = (uint32_t*)FB_START;

    keepScreenOn(); // The work can take longer than the screen saver waits
    if (maxVal < 2) {
        return;
    }

    w       = vmode.width;
    h       = vmode.height;
    l       = w - 50;
    y       = h - 100;
    m       = getEnd(currentVal, maxVal);
    doneEnd = getEnd(doneVal, maxVal);
    for (x = 50; x < l; x++) {
        // Top white line
        fb[y * w + x]       = 0xffffffff;
        fb[(y + 1) * w + x] = 0xffffffff;


        if (x > 55 && x < m) {
            int z;
            for (z = 5; z < 45; z++) {
                fb[(y + z) * w + x] = x < doneEnd ? doneColor : color;
            }
        }


        // Bottom white line
        fb[(y + 50) * w + x] = 0xffffffff;
        fb[(y + 51) * w + x] = 0xffffffff;
    }

    // Draw vertical white lines of the rectangle
    for (; y < h - 50; y++) {
        // left
        fb[y * w + 51]    = 0xffffffff;
        fb[y * w + 50]    = 0xffffffff;
        // right
        fb[y * w + l - 1] = 0xffffffff;
        fb[y * w + l - 2] = 0xffffffff;
    }
}
