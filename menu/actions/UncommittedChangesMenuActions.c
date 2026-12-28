/*
 * UncommittedChangesMenuActions.c
 *
 *  Created on: Jan 9, 2017
 *      Author: cromwelldev
 */

#include "UncommittedChangesMenuActions.h"
#include "BootEEPROM.h"
#include "MenuActions.h"
#include "lib/LPCMod/xblastDebug.h"
#include "misc/ConfirmDialog.h"
#include "stdlib.h"
#include "string.h"
#include "xblast/settings/xblastSettingsChangeTracker.h"
#include "xblast/settings/xblastSettingsDefs.h"
#include <stdbool.h>

// Reverting a single change is only for debug builds
#ifdef DEV_FEATURES
static void revertBackupEEPROMChange(void *ignored);
static void revertBootScriptChange(void *ignored);
static void revertEEPROMChange(void *change);
static void revertOSChange(void *change);

#define REVERT_FUNCTION(function) (function)
#define REVERT_DATA(data)         (data)
#else
#define REVERT_FUNCTION(function) NULL
#define REVERT_DATA(data)         NULL
#endif

bool      changeReverted = false;

TEXTMENU *generateMenuEntries(void) {
    TEXTMENUITEM *itemPtr;
    TEXTMENU     *menuPtr = newTextMenu("");

    cleanOSSettingsChangeListStruct(&osSettingsChangeList);
    cleanEEPROMSettingsChangeListStruct(&eepromChangeList);
    const bool bootScriptChange   = LPCMod_checkForBootScriptChanges();
    const bool backupEEPROMChange = LPCMod_checkForBackupEEPROMChange();
    int        totalChangesCount  = LPCMod_CountNumberOfChangesInSettings(true, &osSettingsChangeList);
    totalChangesCount += generateEEPROMChangeList(true, &eepromChangeList); // generate strings
    totalChangesCount += bootScriptChange + backupEEPROMChange;

    sprintf(menuPtr->szCaption, "Uncommitted Change%s:", totalChangesCount > 1 ? "s" : "");
    menuPtr->smallChars                  = true;
    menuPtr->visibleCount                = 20;
    menuPtr->hideUncommittedChangesLabel = true;

    for (OSSettingsChangeEntry_t *change = osSettingsChangeList.firstChangeEntry; change != NULL; change = change->nextChange) {
        debugSPIPrint(DEBUG_GENERAL_UI, "%s%s\n", change->label, change->changeString);
        itemPtr = addMenuItem(menuPtr, "", REVERT_FUNCTION(revertOSChange), REVERT_DATA(change));
        sprintf(itemPtr->szCaption, "%s ", change->label);
        strcpy(itemPtr->szParameter, change->changeString);
    }

    if (bootScriptChange) {
        debugSPIPrint(DEBUG_GENERAL_UI, "Boot script in flash change\n");
        addMenuItem(menuPtr, "Boot script in flash modified", REVERT_FUNCTION(revertBootScriptChange), NULL);
    }

    if (backupEEPROMChange) {
        debugSPIPrint(DEBUG_GENERAL_UI, "Backup EEPROM modified\n");
        addMenuItem(menuPtr, "Backup EEPROM modified", REVERT_FUNCTION(revertBackupEEPROMChange), NULL);
    }

    for (EEPROMChangeEntry_t *change = eepromChangeList.firstChangeEntry; change != NULL; change = change->nextChange) {
        debugSPIPrint(DEBUG_GENERAL_UI, "%s%s\n", change->label, change->changeString);
        itemPtr = addMenuItem(menuPtr, change->label, REVERT_FUNCTION(revertEEPROMChange), REVERT_DATA(change));
        if (change->eepromModItem == EEPROMModItem_HDDKkey) {
            // Both keys on the same line are wider than a 640 pixels screen.
            const char *newKey = strstr(change->changeString, "-> ") + 3;
            sprintf(itemPtr->szCaption, "%s%.*s\n               ", change->label, newKey - change->changeString, change->changeString);
            strcpy(itemPtr->szParameter, newKey);
        } else {
            strcpy(itemPtr->szParameter, change->changeString);
        }
    }

    if (menuPtr->firstMenuItem == NULL) {
        addMenuItem(menuPtr, "No uncommitted change.", NULL, NULL);
    }

    return menuPtr;
}

#ifdef DEV_FEATURES
// The list is out of date. Close the menu, UncommittedChangesMenuDynamic opens a new one.
static void refreshMenu(void) {
    changeReverted = true;
    breakOutOfMenu = 1;
}

static void revertOSChange(void *change) {
    const OSSettingsChangeEntry_t *entry = change;
    char                           confirmString[120];

    sprintf(confirmString, "Revert change :\n%s %s", entry->label, entry->changeString);
    if (ConfirmDialog(confirmString, true)) {
        return;
    }

    memcpy(entry->newSetting, entry->origSettings, entry->settingSize);
    refreshMenu();
}

static void revertBootScriptChange(void *ignored) {
    if (ConfirmDialog("Revert change :\nBoot script in flash modified", true)) {
        return;
    }

    memcpy(&LPCmodSettings.flashScript, &LPCmodSettingsOrigFromFlash.flashScript, sizeof(LPCmodSettings.flashScript));
    refreshMenu();
}

static void revertBackupEEPROMChange(void *ignored) {
    if (ConfirmDialog("Revert change :\nBackup EEPROM modified", true)) {
        return;
    }

    memcpy(&LPCmodSettings.bakeeprom, &LPCmodSettingsOrigFromFlash.bakeeprom, sizeof(EEPROMDATA));
    refreshMenu();
}

static void revertEEPROMChange(void *change) {
    const EEPROMChangeEntry_t *entry = change;
    char                       confirmString[120];

    sprintf(confirmString, "Revert change :\n%s %s", entry->label, entry->changeString);
    if (ConfirmDialog(confirmString, true)) {
        return;
    }

    revertEEPROMItem(entry->eepromModItem);
    refreshMenu();
}
#endif
