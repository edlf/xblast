// SPDX-License-Identifier: GPL-2.0-or-later

#include "FlashMenuActions.h"
#include "MenuInits.h"
#include "ModchipRegisters.h"
#include "ResetMenuActions.h"
#include "config.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/menu/misc/FileExplorer.h"
#include "xblast/modchip/ModchipBanks.h"
#include "xblast/modchip/ModchipControl.h"

TEXTMENU* TextMenuInit(void) {
    TEXTMENU* menuPtr = newTextMenu("XBlast Mod settings");

    if (hasBootSettings()) {
        addMenuItem(menuPtr, "Boot settings", BootSettingsMenuDynamic, NULL);
    }
    addMenuItem(menuPtr, "System settings", SystemMenuDynamic, NULL);

#ifdef FLASH
    if (hasModchipBanks()) {
        addChildMenu(menuPtr, "Flash menu", BankSelectMenuInit());
    } else if (isXBlastOnTSOP() && xblastSettings.OSsettings.TSOPcontrol) {
        addMenuItem(menuPtr, "Flash menu", TSOPBankSelectMenuDynamic, NULL);
    } else {
        // Nothing to select. Also shown when no XBlast modchip is detected.
        addMenuItemWithValue(menuPtr, "Flash menu", BankSelectDynamic, FlashBank_NoBank);
    }
#endif

    addMenuItem(menuPtr, "File explorer", openFileExplorer, NULL);
    addMenuItem(menuPtr, "FTP server", openFTPServer, NULL);
    addChildMenu(menuPtr, "Drives", DrivesMenuInit());
    addMenuItem(menuPtr, "Scripts", XBlastScriptMenuDynamic, NULL);
    addChildMenu(menuPtr, "Diagnostics", DiagnosticsMenuInit());
    addMenuItem(menuPtr, "Uncommitted change(s)", UncommittedChangesMenuDynamic, NULL);
    addChildMenu(menuPtr, "Power menu", ResetMenuInit());
    if (isXBE()) {
        addMenuItem(menuPtr, "Exit XBlast", ReturnToDashboard, NULL);
    }

    return menuPtr;
}
