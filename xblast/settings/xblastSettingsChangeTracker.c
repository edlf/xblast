// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * xblastSettingsChangeTracker.c
 *
 *  Created on: Aug 11, 2016
 *      Author: cromwelldev
 */

#include "xblastSettingsChangeTracker.h"
#include "BootEEPROM.h"
#include "stdlib.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/menu/Theme.h"
#include "xblastSettings.h"
#include <stddef.h>

OSSettingsChangeList osSettingsChangeList;

void                 settingsTrackerInit(void) {
    osSettingsChangeList.firstChangeEntry = NULL;
}

// setting is an index in settingInfos, here and below
static uint8_t getSettingSize(int setting) {
    switch (settingInfos[setting].kind) {
    case SettingKind_Text:
        return SETTING_TEXT_SIZE;
    case SettingKind_IPAddress:
        return 4;
    default:
        return 1;
    }
}

static void getSettingText(int setting, const uint8_t* value, char* text) {
    switch (settingInfos[setting].kind) {
    case SettingKind_Number:
        sprintf(text, "%u", value[0]);
        break;
    case SettingKind_Hex:
        sprintf(text, "0x%02X", value[0]);
        break;
    case SettingKind_IPAddress:
        sprintf(text, "\"%u.%u.%u.%u\"", value[0], value[1], value[2], value[3]);
        break;
    case SettingKind_Text:
        sprintf(text, "\"%.20s\"", (const char*)value);
        break;
    case SettingKind_Bank:
        sprintf(text, "\"%s\"", getBankName(value[0]));
        break;
    case SettingKind_LEDColor:
        sprintf(text, "\"%s\"", getLEDColorName(value[0]));
        break;
    case SettingKind_LCDType:
        sprintf(text, "\"%s\"", getLCDTypeName(value[0]));
        break;
    case SettingKind_Theme:
        sprintf(text, "\"%s\"", getThemeName(value[0]));
        break;
    case SettingKind_Modchip:
        sprintf(text, "\"%s\"", getModchipChoiceName(value[0]));
        break;
    }
}

static bool isChanged(int setting, const void* original, const void* current) {
    if (settingInfos[setting].kind == SettingKind_Text) {
        return strcmp(original, current) != 0; // What's after the end of the text doesn't matter
    }
    return memcmp(original, current, getSettingSize(setting)) != 0;
}

static void addChange(OSSettingsChangeList* list, int setting, const void* original, void* current) {
    OSSettingsChangeEntry_t* change = calloc(1, sizeof(OSSettingsChangeEntry_t));
    char                     originalText[SETTING_TEXT_SIZE + 2], currentText[SETTING_TEXT_SIZE + 2]; // With the quotes

    if (change == NULL) { // Not enough memory, it's still counted
        return;
    }
    getSettingText(setting, original, originalText);
    getSettingText(setting, current, currentText);
    sprintf(change->changeString, "%s -> %s", originalText, currentText);
    change->label        = settingInfos[setting].name;
    change->origSettings = original;
    change->newSetting   = current;
    change->settingSize  = getSettingSize(setting);

    if (list->firstChangeEntry == NULL) {
        list->firstChangeEntry = change;
    } else {
        OSSettingsChangeEntry_t* last = list->firstChangeEntry;

        while (last->nextChange != NULL) {
            last = last->nextChange;
        }
        last->nextChange = change;
    }
}

uint8_t listSettingsChanges(OSSettingsChangeList* list) {
    uint8_t count = 0;

    for (int i = 0; i < SETTING_COUNT; i++) {
        const void* original = getSetting(&savedSettings, i);
        void*       current  = getSetting(&xblastSettings, i);

        if (isChanged(i, original, current)) {
            count++;
            if (list != NULL) {
                addChange(list, i, original, current);
            }
        }
    }

    return count;
}

bool isBootScriptChanged(void) {
    return xblastSettings.flashScript.scriptSize != savedSettings.flashScript.scriptSize ||
           memcmp(xblastSettings.flashScript.scriptData, savedSettings.flashScript.scriptData, ScriptSavedInFlashMaxSizeInBytes) != 0;
}

bool isBackupEEPROMChanged(void) {
    return memcmp(&xblastSettings.bakeeprom, &savedSettings.bakeeprom, sizeof(EEPROMDATA)) != 0;
}

uint8_t countUncommittedChanges(void) {
    return listSettingsChanges(NULL) + listEEPROMChanges(NULL) + isBootScriptChanged() + isBackupEEPROMChanged();
}

void clearSettingsChanges(OSSettingsChangeList* list) {
    while (list->firstChangeEntry != NULL) {
        OSSettingsChangeEntry_t* change = list->firstChangeEntry;

        list->firstChangeEntry          = change->nextChange;
        free(change);
    }
}
