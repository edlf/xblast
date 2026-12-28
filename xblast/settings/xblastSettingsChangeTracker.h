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
    const char                   *label;
    char                          changeString[20 + 20 + 9]; // "old" -> "new"
    void                         *newSetting;
    void                         *origSettings;
    uint8_t                       settingSize;
    struct OSSettingsChangeEntry *nextChange;
} OSSettingsChangeEntry_t;

typedef struct
{
    uint8_t                  changeCount;
    OSSettingsChangeEntry_t *firstChangeEntry;
} OSSettingsChangeList;

extern OSSettingsChangeList osSettingsChangeList;

void                        settingsTrackerInit(void);

uint8_t                     LPCMod_CountNumberOfChangesInSettings(bool generateChangeStruct, OSSettingsChangeList *output);
bool                        LPCMod_checkForBootScriptChanges(void);
bool                        LPCMod_checkForBackupEEPROMChange(void);
void                        cleanOSSettingsChangeListStruct(OSSettingsChangeList *input);

#endif /* XBLASTSETTINGSCHANGETRACKER_H_ */
