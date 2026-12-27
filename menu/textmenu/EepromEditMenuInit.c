/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "BootIde.h"
#include "EepromEditMenuActions.h"
#include "FlashMenuActions.h"
#include "MenuInits.h"
#include "WebServerOps.h"
#include "lpcmod_v1.h"
#include "string.h"

TEXTMENU *eepromEditMenuDynamic(void) {
    TEXTMENU *menuPtr = newTextMenu("Edit EEPROM content");

    addMenuItem(menuPtr, "Show edited EEPROM image content", displayEditEEPROMBuffer, NULL);
    // Not done: "Edit HDD password", "Edit Serial number"
    addMenuItem(menuPtr, "Edit MAC address", editMACAddress, NULL);
    // Not done: "Edit Online key"
    if (tsaHarddiskInfo[0].m_fDriveExists && tsaHarddiskInfo[0].m_fAtapi == 0) {
        addMenuItem(menuPtr, "Restore from file", restoreEEPROMFromFile, NULL);
    }
    addMenuItemWithValue(menuPtr, "Restore from network", enableNetflash, WebServerOps_EEPROMFlash);
    addMenuItem(menuPtr, "Brute Force Fix EEPROM", bruteForceFixDisplayresult, NULL);
    addMenuItem(menuPtr, "Last resort recovery", LastResortRecovery, NULL);
    addMenuItem(menuPtr, "Save to EEPROM and reboot", confirmSaveToEEPROMChip, NULL);

    return menuPtr;
}
