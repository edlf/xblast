// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _ICONMENU_H_
#define _ICONMENU_H_

#include "drivers/video/video.h"
#include "xblast/modchip/Xenium.h"
#include <stdbool.h>
#include <stdint.h>

typedef struct ICON {
    IconPicture picture;
    uint8_t     bankID;
    const char* szCaption;
    void (*functionPtr)(void*);
    void*        functionDataPtr;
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

// This draws and handles input for the main menu
bool         IconMenu(void);

#endif
