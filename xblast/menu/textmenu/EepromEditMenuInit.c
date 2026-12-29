// SPDX-License-Identifier: GPL-2.0-or-later

#include "EepromEditMenuActions.h"
#include "FlashMenuActions.h"
#include "MenuInits.h"
#include "WebServerOps.h"
#include "string.h"

TEXTMENU* eepromEditMenuDynamic(void) {
    TEXTMENU* menuPtr = newTextMenu("Edit EEPROM content");

    addMenuItem(menuPtr, "Show edited EEPROM image content", displayEditEEPROMBuffer, NULL);
    addMenuItem(menuPtr, "Edit serial number", editSerialNumber, NULL);
    addMenuItem(menuPtr, "Edit MAC address", editMACAddress, NULL);
    addMenuItem(menuPtr, "Edit HDD key", editHDDKey, NULL);
    addMenuItem(menuPtr, "Edit online key", editOnlineKey, NULL);
    addMenuItem(menuPtr, "Restore from file", restoreEEPROMFromFile, NULL);
    addMenuItemWithValue(menuPtr, "Restore from network", enableNetflash, WebServerOps_EEPROMFlash);
    addMenuItem(menuPtr, "Brute Force Fix EEPROM", bruteForceFixDisplayresult, NULL);
    addMenuItem(menuPtr, "Last resort recovery", LastResortRecovery, NULL);
    addMenuItem(menuPtr, "Save to EEPROM and power cycle", confirmSaveToEEPROMChip, NULL);

    return menuPtr;
}
