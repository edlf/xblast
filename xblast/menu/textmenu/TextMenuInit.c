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
#include "config.h"
#include "lpcmod_v1.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/modchip/BootLPCMod.h"

TEXTMENU *TextMenuInit(void) {
    TEXTMENU *menuPtr = newTextMenu("XBlast Mod settings");

    if (isXBlastCompatible() || isXenium()) { // No need to display this menu if no modchip is present.
        addChildMenu(menuPtr, "XBlast settings", ModchipMenuInit());
    }
    addChildMenu(menuPtr, "System settings", SystemMenuInit())->functionPtr = openSystemMenu;
    if (isLCDSupported()) { // LCD is supported on SmartXX & X3 chips.
        addChildMenu(menuPtr, "LCD settings", LCDMenuInit());
    }
    addChildMenu(menuPtr, "Tools", ToolsMenuInit());

#ifdef FLASH
    if (isXBlastOnLPC() || isXenium()) {
        addChildMenu(menuPtr, "Flash menu", BankSelectMenuInit());
    } else if (isXBlastOnTSOP() && LPCmodSettings.OSsettings.TSOPcontrol) {
        addMenuItem(menuPtr, "Flash menu", TSOPBankSelectMenuDynamic, NULL);
    } else {
        // Nothing to select. Also shown when no XBlast modchip is detected.
        addMenuItemWithValue(menuPtr, "Flash menu", BankSelectDynamic, FlashBank_NoBank);
    }
#endif

    addChildMenu(menuPtr, "HDD menu", HDDMenuInit());
    addChildMenu(menuPtr, "CD menu", CDMenuInit());
    addMenuItem(menuPtr, "Xbox information", ShowInfo, NULL);
    addMenuItem(menuPtr, "Uncommitted change(s)", UncommittedChangesMenuDynamic, NULL);
    addChildMenu(menuPtr, "Power menu", ResetMenuInit());
    if (isXBE()) {
        addMenuItem(menuPtr, "Exit XBlast", ReturnToDashboard, NULL);
    }

    return menuPtr;
}
