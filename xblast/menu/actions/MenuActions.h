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

// Where titles are, in pixels. The same for menus and all other pages.
#define TITLE_LEFT   100
#define TITLE_TOP    45
#define TITLE_HEIGHT 52 // With the space under it

// Then moves the cursor to the first line under it
void drawTitle(const char* title, uint32_t color);

// Clears the screen first
void UiHeader(const char* title);
void UIFooter(void);

#endif
