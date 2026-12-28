/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "MenuInits.h"
#include "XBlastScriptMenuActions.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/modchip/BootLPCMod.h"
#include <stddef.h>


static bool hasFlashScript(void) {
    return LPCmodSettings.flashScript.scriptSize > 0;
}

static TEXTMENU* newScriptMenu(void) {
    const bool hasScript = hasFlashScript();
    const bool canSave   = areSettingsInFlash();
    TEXTMENU*  menuPtr   = newTextMenu("Scripts");

    addMenuItem(menuPtr, "Run script from HDD/USB", runScriptFromHDD, NULL);
    if (canSave) {
        addMenuItem(menuPtr, "Save script to flash", saveScriptToFlash, NULL);
    }
    if (canSave && hasScript) {
        addMenuItem(menuPtr, "Delete script from flash", deleteFlashScriptFromFlash, NULL);
    }
    if (hasScript) {
        addMenuItem(menuPtr, "Run script from flash", loadScriptFromFlash, NULL);
    }
    // Without a script these can't be enabled, only disabled.
    if (canSave && (hasScript || LPCmodSettings.OSsettings.runBootScript)) {
        addMenuToggle(menuPtr, "Enable Boot script : ", LPCmodSettings.OSsettings.runBootScript, toggleRunBootScript);
    }
    if (LPCmodSettings.OSsettings.runBankScript || hasBankScript()) {
        addMenuToggle(menuPtr, "Enable Bank script : ", LPCmodSettings.OSsettings.runBankScript, toggleRunBankScript);
    }

    return menuPtr;
}

// Opened again when a script is added to flash or deleted, that changes the entries.
void XBlastScriptMenuDynamic(void* unused) {
    bool hadScript;

    do {
        hadScript = hasFlashScript();
        ResetDrawChildTextMenu(newScriptMenu());
    } while (hadScript != hasFlashScript());
}
