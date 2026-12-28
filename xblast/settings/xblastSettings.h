/*
 * xblastSettings.h
 *
 *  Created on: Aug 11, 2016
 *      Author: cromwelldev
 */

#ifndef XBLASTSETTINGS_H_
#define XBLASTSETTINGS_H_

#include "xblastSettingsDefs.h"

void        populateSettingsStructWithDefault(_LPCmodSettings *LPCmodSettings);

const char *LPCMod_LCDBankString(unsigned char bankID);

const char *getSpecialSettingString(unsigned char SpecialSettingindex, unsigned char value);

bool        emergencyRecoverSettings(void);

void        followSMCFanSpeed(void);

#endif /* XBLASTSETTINGS_H_ */
