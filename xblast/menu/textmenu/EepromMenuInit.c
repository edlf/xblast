/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "MenuInits.h"
#include "ToolsMenuActions.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/settings/xblastSettingsDefs.h"
#include <stddef.h>

TEXTMENU *EepromMenuInit(void) {
    TEXTMENU *menuPtr = newTextMenu("EEPROM");

    saveEEPROMPtr     = NULL; // Not the one of a previous menu
    if (areSettingsInFlash()) {
        saveEEPROMPtr    = addMenuItem(menuPtr, "Save EEPROM to modchip", saveEEPromToFlash, NULL);
        restoreEEPROMPtr = addMenuItem(menuPtr, "Restore EEPROM from modchip", restoreEEPromFromFlash, NULL);
#ifdef DEV_FEATURES
        eraseEEPROMPtr = addMenuItem(menuPtr, "Erase EEPROM from modchip", eraseEEPromFromFlash, NULL);
#endif
    }

    // Dangerous stuff is going on in there.
    editEEPROMPtr = addMenuItem(menuPtr, "Edit EEPROM content", warningDisplayEepromEditMenu, NULL);

    // Not before the entry above, its links are changed when there is no EEPROM backup on the modchip.
    addMenuItem(menuPtr, "Dump EEPROM to HDD/USB", dumpEEPROM, NULL);

    // The backup entries don't exist without a modchip to save to.
    if (saveEEPROMPtr != NULL && EepromSanityCheck(&LPCmodSettings.bakeeprom) == EEPROM_EncryptInvalid) {
        saveEEPROMPtr->nextMenuItem     = editEEPROMPtr;
        editEEPROMPtr->previousMenuItem = saveEEPROMPtr;
    }

    return menuPtr;
}
