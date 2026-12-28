/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "MenuInits.h"
#include "ResetMenuActions.h"
#include "config.h"
#include "lpcmod_v1.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/modchip/BootLPCMod.h"

TEXTMENU *TextMenuInit(void) {
    TEXTMENU *menuPtr = newTextMenu("XBlast Mod settings");

    if (hasBootSettings()) {
        addMenuItem(menuPtr, "Boot settings", BootSettingsMenuDynamic, NULL);
    }
    addMenuItem(menuPtr, "System settings", SystemMenuDynamic, NULL);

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

    addChildMenu(menuPtr, "Drives", DrivesMenuInit());
    addChildMenu(menuPtr, "EEPROM", EepromMenuInit());
    addMenuItem(menuPtr, "Scripts", XBlastScriptMenuDynamic, NULL);
    addChildMenu(menuPtr, "Diagnostics", DiagnosticsMenuInit());
    addMenuItem(menuPtr, "Uncommitted change(s)", UncommittedChangesMenuDynamic, NULL);
    addChildMenu(menuPtr, "Power menu", ResetMenuInit());
    if (isXBE()) {
        addMenuItem(menuPtr, "Exit XBlast", ReturnToDashboard, NULL);
    }

    return menuPtr;
}
