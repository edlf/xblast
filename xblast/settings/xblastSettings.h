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

#define MIN_FAN_SPEED 10 // In percent. Never stop the fan.
#define MAX_FAN_SPEED 100

void        populateSettingsStructWithDefault(_LPCmodSettings* settings);

// Settings can come from another modchip or an older version. Banks that this one doesn't have are replaced by the menu.
void        validateSettings(_LPCmodSettings* settings);

const char* LPCMod_LCDBankString(uint8_t bankID);

// As shown to the user. NULL if it's not a valid value.
const char* getBankName(uint8_t bank);
const char* getLEDColorName(uint8_t color);
const char* getLCDTypeName(uint8_t type);
bool        isLCDAddress(uint8_t address); // If an I2C display can have it

bool        emergencyRecoverSettings(void);

uint8_t     limitFanSpeed(uint8_t speed);
void        followSMCFanSpeed(void);

#endif /* XBLASTSETTINGS_H_ */
