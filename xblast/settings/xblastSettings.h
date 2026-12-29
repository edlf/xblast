// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * xblastSettings.h
 *
 *  Created on: Aug 11, 2016
 *      Author: cromwelldev
 */

#ifndef XBLASTSETTINGS_H_
#define XBLASTSETTINGS_H_

#include "xblastSettingsDefs.h"

void        populateSettingsStructWithDefault(_LPCmodSettings* LPCmodSettings);

// Settings can come from another modchip or an older version. Banks that this one doesn't have are replaced by the menu.
void        validateSettings(_LPCmodSettings* settings);

const char* LPCMod_LCDBankString(uint8_t bankID);

const char* getSpecialSettingString(uint8_t SpecialSettingindex, uint8_t value);

bool        emergencyRecoverSettings(void);

void        followSMCFanSpeed(void);

#endif /* XBLASTSETTINGS_H_ */
