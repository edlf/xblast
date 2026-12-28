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

void UiHeader(char* title);
void UIFooter(void);

#endif
