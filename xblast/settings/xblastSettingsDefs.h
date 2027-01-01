// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * xblastSettingsDefs.h
 *
 *  Created on: Aug 11, 2016
 *      Author: cromwelldev
 */

#ifndef XBLASTSETTINGSDEFS_H_
#define XBLASTSETTINGSDEFS_H_

// Values of lcdType
#define LCDTYPE_HD44780 0x0u
#define LCDTYPE_KS0073  0x1u
#define LCDTYPE_US2066  0x2u // Only on a Modxo
#define LCDTYPE_COUNT   3

#define HDD4780_DEFAULT_NBLINES  4
#define HDD4780_DEFAULT_LINELGTH 20
#define DEFAULT_LCD_ADDRESS      0x27

#include "XBlastSettingsDefs_V1.h"

// Current settings version
// Change when newer version is made
// Migrate settings to current version(if necessary) on fetch from flash to avoid issues.
typedef XBlastSettings_V1 XBlastSettings;
#define CurrentSettingsVersionNumber 1

// Globals
extern XBlastSettings xblastSettings;
extern XBlastSettings savedSettings;

// How a setting is written in xblast.cfg, and what it takes in XBlastSettings
typedef enum {
    SettingKind_Number,    // 1 byte. Also the ones that are on or off.
    SettingKind_IPAddress, // 4 bytes
    SettingKind_Text,      // SETTING_TEXT_SIZE bytes
    SettingKind_Bank,      // The others are 1 byte, with a name for each value
    SettingKind_LEDColor,
    SettingKind_LCDType,
    SettingKind_Hex, // Written in hexadecimal
    SettingKind_Theme,
    SettingKind_Modchip
} SettingKind;

#define SETTING_TEXT_LENGTH 20
#define SETTING_TEXT_SIZE   (SETTING_TEXT_LENGTH + 1)

typedef struct {
    const char* name; // In xblast.cfg, with the equal sign
    SettingKind kind;
    uint32_t    offset; // In XBlastSettings
} SettingInfo;

#define SETTING_COUNT 41

// In the order they are saved and shown. To add a setting: a line there, one more in SETTING_COUNT, and its default value.
extern const SettingInfo settingInfos[SETTING_COUNT];

// Where the value of a setting is. setting is its index in settingInfos.
void*                    getSetting(XBlastSettings* settings, int setting);

#endif /* XBLASTSETTINGSDEFS_H_ */
