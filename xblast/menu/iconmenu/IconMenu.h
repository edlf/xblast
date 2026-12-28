// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _ICONMENU_H_
#define _ICONMENU_H_

#include "drivers/video/video.h"
#include "xblast/modchip/Xenium.h"
#include <stdbool.h>
#include <stdint.h>

#define XENIUM_CAPTION_SIZE 50

struct ICON;

typedef struct ICON {
    IconPicture picture;
    uint8_t     bankID;
    char*       szCaption;
    void (*functionPtr)(void*);
    void*        functionDataPtr;
    bool         dataPtrAlloc;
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

// Adds a new icon into the menu - they are displayed in the order added.

// This draws and handles input for the main menu
bool         IconMenu(void);

#endif
