/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "InfoMenuActions.h"
#include "MenuInits.h"
#include "ResetMenuActions.h"
#include "VideoInitialization.h"
#include "config.h"
#include "lib/LPCMod/BootLPCMod.h"
#include "lpcmod_v1.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"

TEXTMENU *TextMenuInit(void) {

    TEXTMENUITEM *itemPtr;
    TEXTMENU     *menuPtr;

    // Create the root menu - MANDATORY
    menuPtr = malloc(sizeof(TEXTMENU));
    memset(menuPtr, 0x00, sizeof(TEXTMENU)); // Sets timeout and visibleCount to 0.
    strcpy(menuPtr->szCaption, "XBlast Mod settings");
    menuPtr->firstMenuItem = NULL;


    if (isXBlastCompatible()) // No need to display this menu if no modchip is present.
    {
        // XBlast(modchip) SETTINGS MENU
        itemPtr = calloc(1, sizeof(TEXTMENUITEM));
        strcpy(itemPtr->szCaption, "XBlast settings");
        itemPtr->functionPtr     = DrawChildTextMenu;
        itemPtr->functionDataPtr = ModchipMenuInit();
        TextMenuAddItem(menuPtr, itemPtr);
    }

    // SYSTEM SETTINGS MENU
    itemPtr = calloc(1, sizeof(TEXTMENUITEM));
    strcpy(itemPtr->szCaption, "System settings");
    itemPtr->functionPtr     = DrawChildTextMenu;
    itemPtr->functionDataPtr = SystemMenuInit();
    TextMenuAddItem(menuPtr, itemPtr);

    if (isLCDSupported()) // No need to display this menu if no modchip is present.
    {                     // LCD is supported on SmartXX & X3 chips.
        // LCD SETTINGS MENU
        itemPtr = calloc(1, sizeof(TEXTMENUITEM));
        strcpy(itemPtr->szCaption, "LCD settings");
        itemPtr->functionPtr     = DrawChildTextMenu;
        itemPtr->functionDataPtr = LCDMenuInit();
        TextMenuAddItem(menuPtr, itemPtr);
    }

    // TOOLS MENU
    itemPtr = calloc(1, sizeof(TEXTMENUITEM));
    strcpy(itemPtr->szCaption, "Tools");
    itemPtr->functionPtr     = DrawChildTextMenu;
    itemPtr->functionDataPtr = ToolsMenuInit();
    TextMenuAddItem(menuPtr, itemPtr);


#ifdef FLASH
    if (isXBlastOnTSOP()) {
        // FLASH MENU
        itemPtr = calloc(1, sizeof(TEXTMENUITEM));
        strcpy(itemPtr->szCaption, "Flash menu");
        if (LPCmodSettings.OSsettings.TSOPcontrol) {
            itemPtr->functionPtr = TSOPBankSelectMenuDynamic;
        } else {
            itemPtr->functionPtr                   = BankSelectDynamic;
            itemPtr->functionDataPtr               = malloc(sizeof(FlashBank));
            *(FlashBank *)itemPtr->functionDataPtr = FlashBank_NoBank;
            itemPtr->dataPtrAlloc                  = true;
        }
        TextMenuAddItem(menuPtr, itemPtr);
    } else if (isXBlastOnLPC()) {
        // FLASH MENU
        itemPtr = calloc(1, sizeof(TEXTMENUITEM));
        strcpy(itemPtr->szCaption, "Flash menu");
        itemPtr->functionPtr     = DrawChildTextMenu;
        itemPtr->functionDataPtr = BankSelectMenuInit();
        TextMenuAddItem(menuPtr, itemPtr);
    } else {
        // FLASH MENU. Shown when no XBlast modchip is detected.
        itemPtr = calloc(1, sizeof(TEXTMENUITEM));
        strcpy(itemPtr->szCaption, "Flash menu");
        itemPtr->functionPtr                   = BankSelectDynamic;
        itemPtr->functionDataPtr               = malloc(sizeof(FlashBank));
        *(FlashBank *)itemPtr->functionDataPtr = FlashBank_NoBank;
        itemPtr->dataPtrAlloc                  = true;
        TextMenuAddItem(menuPtr, itemPtr);
    }
#endif

    // HDD MENU
    itemPtr = calloc(1, sizeof(TEXTMENUITEM));
    strcpy(itemPtr->szCaption, "HDD menu");
    itemPtr->functionPtr     = DrawChildTextMenu;
    itemPtr->functionDataPtr = HDDMenuInit();
    TextMenuAddItem(menuPtr, itemPtr);

    // CD MENU
    itemPtr = calloc(1, sizeof(TEXTMENUITEM));
    strcpy(itemPtr->szCaption, "CD menu");
    itemPtr->functionPtr     = DrawChildTextMenu;
    itemPtr->functionDataPtr = CDMenuInit();
    TextMenuAddItem(menuPtr, itemPtr);

    // Xbox information
    itemPtr = calloc(1, sizeof(TEXTMENUITEM));
    strcpy(itemPtr->szCaption, "Xbox information");
    itemPtr->functionPtr = ShowInfo;
    TextMenuAddItem(menuPtr, itemPtr);

    // Uncommitted changes
    itemPtr = calloc(1, sizeof(TEXTMENUITEM));
    strcpy(itemPtr->szCaption, "Uncommitted change(s)");
    itemPtr->functionPtr = UncommittedChangesMenuDynamic;
    TextMenuAddItem(menuPtr, itemPtr);

    // Power Menu
    itemPtr = calloc(1, sizeof(TEXTMENUITEM));
    strcpy(itemPtr->szCaption, "Power menu");
    itemPtr->functionPtr     = DrawChildTextMenu;
    itemPtr->functionDataPtr = ResetMenuInit();
    TextMenuAddItem(menuPtr, itemPtr);

    if (isXBE()) {
        // Return to dashboard
        itemPtr = calloc(1, sizeof(TEXTMENUITEM));
        strcpy(itemPtr->szCaption, "Return to dashboard");
        itemPtr->functionPtr = ReturnToDashboard;
        TextMenuAddItem(menuPtr, itemPtr);
    }

    return menuPtr;
}
