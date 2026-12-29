// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _MENUACTIONS_H_
#define _MENUACTIONS_H_

#include "TextMenu.h"
#include <stdint.h>

// For the icon->text menu jump
void AdvancedMenu(void* menu);

// Used to display child menus
void DrawChildTextMenu(void* menu);
void ResetDrawChildTextMenu(TEXTMENU* menu);
void DrawLargeHDDTextMenu(uint8_t drive);

// Also frees the menus added with addChildMenu()
void freeTextMenuAllocMem(TEXTMENU* menu);

// Where titles are, in pixels. The same for menus and all other pages. They are in the center.
#define TITLE_INDENT 100 // What they leave free, for setFittingCaption()
#define TITLE_TOP    45
#define TITLE_HEIGHT 52 // With the space under it

// Then moves the cursor to the first line under it
void drawTitle(const char* title, uint32_t color);

// Clears the screen first
void UiHeader(const char* title);
// At the bottom of the screen, or under the text if that doesn't leave enough room. Then waits for B or Back.
void UIFooter(void);
// The same. Until then, update is called again and again.
void UIFooterWithUpdates(void (*update)(void* context), void* context);

// In the text of printCenteredBlock(), the color from there on
#define TEXT_WHITE  "\3"
#define TEXT_ORANGE "\4"
#define TEXT_GREEN  "\5"
#define TEXT_RED    "\6"

// The longest line is in the center, and the others start where it does.
void printCenteredBlock(const char* text);

#endif
