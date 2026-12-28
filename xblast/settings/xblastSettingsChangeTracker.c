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
#include "xblastSettings.h"
#include "xblastSettingsImportExport.h"
#include <stddef.h>

#define TEXT_SIZE sizeof(LPCmodSettings.OSsettings.biosName512Bank) // Same for every text setting

OSSettingsChangeList osSettingsChangeList;

void                 settingsTrackerInit(void) {
    osSettingsChangeList.changeCount      = 0;
    osSettingsChangeList.firstChangeEntry = NULL;
}

// setting: index in xblastcfgstrings, here and below
static bool isTextSetting(int setting) {
    return setting >= TEXTPARAMGROUP && setting < SPECIALPARAMGROUP;
}

static void* getSetting(const _settingsPtrStruct* settings, int setting) {
    if (setting < IPTEXTPARAMGROUP) {
        return settings->settingsPtrArray[setting];
    }
    if (setting < TEXTPARAMGROUP) {
        return settings->IPsettingsPtrArray[setting - IPTEXTPARAMGROUP];
    }
    if (setting < SPECIALPARAMGROUP) {
        return settings->textSettingsPtrArray[setting - TEXTPARAMGROUP];
    }
    return settings->specialCasePtrArray[setting - SPECIALPARAMGROUP];
}

static uint8_t getSettingSize(int setting) {
    if (isTextSetting(setting)) {
        return TEXT_SIZE;
    }
    return (setting >= IPTEXTPARAMGROUP && setting < TEXTPARAMGROUP) ? 4 : 1; // An IP address, or a number
}

static void getSettingText(int setting, const void* value, char* text) {
    const uint8_t* bytes = value;

    if (setting < IPTEXTPARAMGROUP) {
        sprintf(text, "%u", bytes[0]);
    } else if (setting < TEXTPARAMGROUP) {
        sprintf(text, "\"%u.%u.%u.%u\"", bytes[0], bytes[1], bytes[2], bytes[3]);
    } else if (setting < SPECIALPARAMGROUP) {
        sprintf(text, "\"%.20s\"", (const char*)value);
    } else {
        sprintf(text, "\"%s\"", getSpecialSettingString(setting - SPECIALPARAMGROUP, bytes[0]));
    }
}

static bool isChanged(int setting, const void* original, const void* current) {
    if (isTextSetting(setting)) {
        return strcmp(original, current) != 0; // What's after the end of the text doesn't matter
    }
    return memcmp(original, current, getSettingSize(setting)) != 0;
}

static void addChange(OSSettingsChangeList* list, int setting, void* original, void* current) {
    OSSettingsChangeEntry_t* change = calloc(1, sizeof(OSSettingsChangeEntry_t));
    char                     originalText[TEXT_SIZE + 2], currentText[TEXT_SIZE + 2]; // With the quotes

    getSettingText(setting, original, originalText);
    getSettingText(setting, current, currentText);
    sprintf(change->changeString, "%s -> %s", originalText, currentText);
    change->label        = xblastcfgstrings[setting];
    change->origSettings = original;
    change->newSetting   = current;
    change->settingSize  = getSettingSize(setting);

    list->changeCount++;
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
    _settingsPtrStruct originalSettings;
    uint8_t            count = 0;

    setCFGFileTransferPtr(&LPCmodSettingsOrigFromFlash, &originalSettings);

    for (int i = 0; i < NBTXTPARAMS; i++) {
        void* original = getSetting(&originalSettings, i);
        void* current  = getSetting(&settingsPtrStruct, i);

        if (isChanged(i, original, current)) {
            count++;
            if (list != NULL) {
                addChange(list, i, original, current);
            }
        }
    }

    return count;
}

bool LPCMod_checkForBootScriptChanges(void) {
    return LPCmodSettings.flashScript.scriptSize != LPCmodSettingsOrigFromFlash.flashScript.scriptSize ||
           memcmp(LPCmodSettings.flashScript.scriptData, LPCmodSettingsOrigFromFlash.flashScript.scriptData, ScriptSavedInFlashMaxSizeInBytes) != 0;
}

bool LPCMod_checkForBackupEEPROMChange(void) {
    return memcmp(&LPCmodSettings.bakeeprom, &LPCmodSettingsOrigFromFlash.bakeeprom, sizeof(EEPROMDATA)) != 0;
}

uint8_t countUncommittedChanges(void) {
    return listSettingsChanges(NULL) + listEEPROMChanges(NULL) + LPCMod_checkForBootScriptChanges() + LPCMod_checkForBackupEEPROMChange();
}

void cleanOSSettingsChangeListStruct(OSSettingsChangeList* input) {
    OSSettingsChangeEntry_t* nextEntry;
    OSSettingsChangeEntry_t* curEntry = input->firstChangeEntry;

    while (curEntry != NULL) {
        nextEntry = curEntry->nextChange;
        free(curEntry);
        curEntry = nextEntry;
    }

    input->changeCount      = 0;
    input->firstChangeEntry = NULL;
}
