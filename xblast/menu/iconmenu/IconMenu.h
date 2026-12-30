// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _ICONMENU_H_
#define _ICONMENU_H_

#include "drivers/video/video.h"
#include "xblast/modchip/Xenium.h"
#include <stdbool.h>
#include <stdint.h>

// Where its text is, below the header. The icons come after it.
#define ICON_MENU_TOP (vmode.ymargin + 116)

typedef struct ICON {
    IconPicture picture;
    uint8_t     bankID;
    const char* caption;
    void (*action)(void*);
    void*        actionData;
    struct ICON* previousIcon;
    struct ICON* nextIcon;
} ICON;

extern ICON* selectedIcon;

extern ICON* icon512BankIcon;
extern ICON* icon256BankIcon;
extern ICON* iconXeniumBankIcons[XENIUM_BANK_COUNT];
extern ICON* iconFullTSOPBankIcon;
extern ICON* iconSplitTSOPBank0Icon;
extern ICON* iconSplitTSOPBank1Icon;
extern ICON* advancedMenuIcon;

// The main menu, on top of what's on the screen. Never returns, except in the tests.
void         IconMenu(void);

#endif
