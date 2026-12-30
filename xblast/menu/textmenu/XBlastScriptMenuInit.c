// SPDX-License-Identifier: GPL-2.0-or-later

#include "MenuInits.h"
#include "XBlastScriptMenuActions.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/modchip/ModchipControl.h"
#include <stddef.h>


static bool hasFlashScript(void) {
    return xblastSettings.flashScript.scriptSize > 0;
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
    if (canSave && (hasScript || xblastSettings.OSsettings.runBootScript)) {
        addMenuToggle(menuPtr, "Enable Boot script : ", xblastSettings.OSsettings.runBootScript, toggleRunBootScript);
    }
    if (xblastSettings.OSsettings.runBankScript || hasBankScript()) {
        addMenuToggle(menuPtr, "Enable Bank script : ", xblastSettings.OSsettings.runBankScript, toggleRunBankScript);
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
