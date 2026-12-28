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
    TEXTMENU *menuPtr = newTextMenu("XBlast Mod settings");

    if (isXBlastCompatible() || isXenium()) { // No need to display this menu if no modchip is present.
        addMenuItem(menuPtr, "XBlast settings", DrawChildTextMenu, ModchipMenuInit());
    }
    addMenuItem(menuPtr, "System settings", openSystemMenu, SystemMenuInit());
    if (isLCDSupported()) { // LCD is supported on SmartXX & X3 chips.
        addMenuItem(menuPtr, "LCD settings", DrawChildTextMenu, LCDMenuInit());
    }
    addMenuItem(menuPtr, "Tools", DrawChildTextMenu, ToolsMenuInit());

#ifdef FLASH
    if (isXBlastOnLPC() || isXenium()) {
        addMenuItem(menuPtr, "Flash menu", DrawChildTextMenu, BankSelectMenuInit());
    } else if (isXBlastOnTSOP() && LPCmodSettings.OSsettings.TSOPcontrol) {
        addMenuItem(menuPtr, "Flash menu", TSOPBankSelectMenuDynamic, NULL);
    } else {
        // Nothing to select. Also shown when no XBlast modchip is detected.
        addMenuItemWithValue(menuPtr, "Flash menu", BankSelectDynamic, FlashBank_NoBank);
    }
#endif

    addMenuItem(menuPtr, "HDD menu", DrawChildTextMenu, HDDMenuInit());
    addMenuItem(menuPtr, "CD menu", DrawChildTextMenu, CDMenuInit());
    addMenuItem(menuPtr, "Xbox information", ShowInfo, NULL);
    addMenuItem(menuPtr, "Uncommitted change(s)", UncommittedChangesMenuDynamic, NULL);
    addMenuItem(menuPtr, "Power menu", DrawChildTextMenu, ResetMenuInit());
    if (isXBE()) {
        addMenuItem(menuPtr, "Return to dashboard", ReturnToDashboard, NULL);
    }

    return menuPtr;
}
