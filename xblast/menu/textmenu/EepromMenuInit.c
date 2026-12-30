// SPDX-License-Identifier: GPL-2.0-or-later

#include "MenuInits.h"
#include "ToolsMenuActions.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/settings/xblastSettingsDefs.h"
#include <stddef.h>

static TEXTMENU* newEepromMenu(void) {
    TEXTMENU* menuPtr = newTextMenu("EEPROM");

    if (areSettingsInFlash()) {
        addMenuItem(menuPtr, "Save EEPROM to modchip", saveEEPromToFlash, NULL);
        if (EepromSanityCheck(&LPCmodSettings.bakeeprom) != EEPROM_EncryptInvalid) {
            addMenuItem(menuPtr, "Restore EEPROM from modchip", restoreEEPromFromFlash, NULL);
#ifdef DEV_FEATURES
            addMenuItem(menuPtr, "Erase EEPROM from modchip", eraseEEPromFromFlash, NULL);
#endif
        }
    }
    // Dangerous stuff is going on in there.
    addMenuItem(menuPtr, "Edit EEPROM content", warningDisplayEepromEditMenu, NULL);
    addMenuItem(menuPtr, "Dump EEPROM to HDD/USB", dumpEEPROM, NULL);

    return menuPtr;
}

// Opened again when the backup on the modchip changes
void EepromMenuDynamic(void* unused) {
    do {
        eepromBackupReplaced = false;
        ResetDrawChildTextMenu(newEepromMenu());
    } while (eepromBackupReplaced);
}
