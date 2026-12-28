// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef MENU_MISC_SCROLLBAR_H_
#define MENU_MISC_SCROLLBAR_H_

#include <stdint.h>

// In pixels
#define SCROLL_BAR_WIDTH  8
#define SCROLL_BAR_MARGIN 40 // From the right of the screen
#define SCROLL_BAR_GAP    8  // Next to the text

// For a list that shows visibleCount entries, starting with the one at index first. Draws nothing if they all fit.
void drawScrollBar(uint32_t left, uint32_t top, uint32_t height, uint32_t first, uint32_t visibleCount, uint32_t count);

#endif /* MENU_MISC_SCROLLBAR_H_ */
