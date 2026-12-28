// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * xblastSettingsChangeTracker.h
 *
 *  Created on: Aug 11, 2016
 *      Author: cromwelldev
 */

#ifndef XBLASTSETTINGSCHANGETRACKER_H_
#define XBLASTSETTINGSCHANGETRACKER_H_

#include <stdbool.h>
#include <stdint.h>

typedef struct OSSettingsChangeEntry {
    const char*                   label;
    char                          changeString[20 + 20 + 9]; // "old" -> "new"
    void*                         newSetting;
    void*                         origSettings;
    uint8_t                       settingSize;
    struct OSSettingsChangeEntry* nextChange;
} OSSettingsChangeEntry_t;

typedef struct
{
    uint8_t                  changeCount;
    OSSettingsChangeEntry_t* firstChangeEntry;
} OSSettingsChangeList;

extern OSSettingsChangeList osSettingsChangeList;

void                        settingsTrackerInit(void);

// Returns how many settings are different from the saved ones, and adds them to the list if it isn't NULL
uint8_t                     listSettingsChanges(OSSettingsChangeList* list);
bool                        LPCMod_checkForBootScriptChanges(void);
bool                        LPCMod_checkForBackupEEPROMChange(void);

// Everything that isn't saved yet: settings, boot script, EEPROM and its backup
uint8_t                     countUncommittedChanges(void);
void                        cleanOSSettingsChangeListStruct(OSSettingsChangeList* input);

#endif /* XBLASTSETTINGSCHANGETRACKER_H_ */
