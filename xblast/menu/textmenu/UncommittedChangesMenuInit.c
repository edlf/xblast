// SPDX-License-Identifier: GPL-2.0-or-later

#include "BootEEPROM.h"
#include "MenuInits.h"
#include "UncommittedChangesMenuActions.h"
#include "xblast/settings/xblastSettingsChangeTracker.h"

void UncommittedChangesMenuDynamic(void* nothing) {
    do {
        changeReverted = false;
        ResetDrawChildTextMenu(generateMenuEntries());
    } while (changeReverted);
    cleanOSSettingsChangeListStruct(&osSettingsChangeList);
    cleanEEPROMSettingsChangeListStruct(&eepromChangeList);
}
