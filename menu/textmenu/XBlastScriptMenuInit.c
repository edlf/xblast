/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "BootIde.h"
#include "MenuInits.h"
#include "XBlastScriptMenuActions.h"
#include "boot.h"
#include "lib/LPCMod/BootLPCMod.h"
#include "lpcmod_v1.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"


// Some entries depend on the script saved in flash.
void XBlastScriptMenuDynamic(void *unused) {
    const bool    hasHDD = tsaHarddiskInfo[0].m_fDriveExists && tsaHarddiskInfo[0].m_fAtapi == 0;
    TEXTMENUITEM *itemPtr;
    TEXTMENU     *menuPtr;

    menuPtr = calloc(1, sizeof(TEXTMENU));
    strcpy(menuPtr->szCaption, "XBlast scripts");

    // Run Script.
    if (hasHDD) {
        itemPtr = calloc(1, sizeof(TEXTMENUITEM));
        strcpy(itemPtr->szCaption, "Run script from HDD");
        itemPtr->functionPtr = runScriptFromHDD;
        TextMenuAddItem(menuPtr, itemPtr);
    }

    // Save script to flash.
    if (isXBE() == false || isXBlastOnLPC()) {
        if (hasHDD) {
            itemPtr = calloc(1, sizeof(TEXTMENUITEM));
            strcpy(itemPtr->szCaption, "Save script to flash");
            itemPtr->functionPtr = saveScriptToFlash;
            TextMenuAddItem(menuPtr, itemPtr);
        }

        if (LPCmodSettings.flashScript.scriptSize > 0) {
            itemPtr = calloc(1, sizeof(TEXTMENUITEM));
            strcpy(itemPtr->szCaption, "Delete script from flash");
            itemPtr->functionPtr = deleteFlashScriptFromFlash;
            TextMenuAddItem(menuPtr, itemPtr);
        }
    }

    // Load script from flash.
    if (LPCmodSettings.flashScript.scriptSize > 0) {
        itemPtr = calloc(1, sizeof(TEXTMENUITEM));
        strcpy(itemPtr->szCaption, "Run script from flash");
        itemPtr->functionPtr = loadScriptFromFlash;
        TextMenuAddItem(menuPtr, itemPtr);
    }

    // No need to show this item if there's no way to persist setting.
    if (isXBE() == false || isXBlastOnLPC()) {
        itemPtr = calloc(1, sizeof(TEXTMENUITEM));
        strcpy(itemPtr->szCaption, "Enable Boot script : ");
        sprintf(itemPtr->szParameter, "%s", LPCmodSettings.OSsettings.runBootScript ? "Yes" : "No");
        itemPtr->functionPtr          = toggleRunBootScript;
        itemPtr->functionDataPtr      = itemPtr->szParameter;
        itemPtr->functionLeftPtr      = toggleRunBootScript;
        itemPtr->functionLeftDataPtr  = itemPtr->szParameter;
        itemPtr->functionRightPtr     = toggleRunBootScript;
        itemPtr->functionRightDataPtr = itemPtr->szParameter;
        TextMenuAddItem(menuPtr, itemPtr);
    }

    itemPtr = calloc(1, sizeof(TEXTMENUITEM));
    strcpy(itemPtr->szCaption, "Enable Bank script : ");
    sprintf(itemPtr->szParameter, "%s", LPCmodSettings.OSsettings.runBankScript ? "Yes" : "No");
    itemPtr->functionPtr          = toggleRunBankScript;
    itemPtr->functionDataPtr      = itemPtr->szParameter;
    itemPtr->functionLeftPtr      = toggleRunBankScript;
    itemPtr->functionLeftDataPtr  = itemPtr->szParameter;
    itemPtr->functionRightPtr     = toggleRunBankScript;
    itemPtr->functionRightDataPtr = itemPtr->szParameter;
    TextMenuAddItem(menuPtr, itemPtr);

    ResetDrawChildTextMenu(menuPtr);
}
