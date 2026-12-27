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
    const bool hasHDD    = tsaHarddiskInfo[0].m_fDriveExists && tsaHarddiskInfo[0].m_fAtapi == 0;
    const bool hasScript = LPCmodSettings.flashScript.scriptSize > 0;
    const bool canSave   = isXBE() == false || isXBlastOnLPC();
    TEXTMENU  *menuPtr   = newTextMenu("XBlast scripts");

    if (hasHDD) {
        addMenuItem(menuPtr, "Run script from HDD", runScriptFromHDD, NULL);
    }
    if (canSave && hasHDD) {
        addMenuItem(menuPtr, "Save script to flash", saveScriptToFlash, NULL);
    }
    if (canSave && hasScript) {
        addMenuItem(menuPtr, "Delete script from flash", deleteFlashScriptFromFlash, NULL);
    }
    if (hasScript) {
        addMenuItem(menuPtr, "Run script from flash", loadScriptFromFlash, NULL);
    }
    // No need to show this item if there's no way to persist setting.
    if (canSave) {
        addMenuToggle(menuPtr, "Enable Boot script : ", LPCmodSettings.OSsettings.runBootScript, toggleRunBootScript);
    }
    addMenuToggle(menuPtr, "Enable Bank script : ", LPCmodSettings.OSsettings.runBankScript, toggleRunBankScript);

    ResetDrawChildTextMenu(menuPtr);
}
