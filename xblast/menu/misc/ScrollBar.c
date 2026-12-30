// SPDX-License-Identifier: GPL-2.0-or-later

#include "ScrollBar.h"
#include "BootVideo.h"
#include "video.h"

#define MIN_THUMB_HEIGHT 12

void drawScrollBar(uint32_t left, uint32_t top, uint32_t height, uint32_t first, uint32_t visibleCount, uint32_t count) {
    uint32_t thumbHeight, thumbTop, thumbBottom;

    if (count <= visibleCount || height <= MIN_THUMB_HEIGHT) {
        return;
    }

    thumbHeight = height * visibleCount / count;
    if (thumbHeight < MIN_THUMB_HEIGHT) {
        thumbHeight = MIN_THUMB_HEIGHT;
    }
    // Only touches the bottom with the last entry on the screen
    thumbTop    = top + (height - thumbHeight) * first / (count - visibleCount);
    thumbBottom = thumbTop + thumbHeight;

    // Each pixel only once, or it would flicker
    BootVideoFillRectangle(left, top, SCROLL_BAR_WIDTH, thumbTop - top, getTheme()->border);
    BootVideoFillRectangle(left, thumbTop, SCROLL_BAR_WIDTH, thumbHeight, getTheme()->dimText);
    BootVideoFillRectangle(left, thumbBottom, SCROLL_BAR_WIDTH, top + height - thumbBottom, getTheme()->border);
}

// 2 lines thick so it doesn't flicker on interlaced TVs
void drawBorder(uint32_t left, uint32_t top, uint32_t width, uint32_t height, uint32_t color) {
    BootVideoFillRectangle(left, top, width, BORDER_WIDTH, color);
    BootVideoFillRectangle(left, top + height - BORDER_WIDTH, width, BORDER_WIDTH, color);
    BootVideoFillRectangle(left, top + BORDER_WIDTH, BORDER_WIDTH, height - 2 * BORDER_WIDTH, color);
    BootVideoFillRectangle(left + width - BORDER_WIDTH, top + BORDER_WIDTH, BORDER_WIDTH, height - 2 * BORDER_WIDTH, color);
}
