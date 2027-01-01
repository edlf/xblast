// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * XBlastSettingsDefs_V1.h
 *
 *  Created on: Dec 9, 2016
 *      Author: cromwelldev
 */

#ifndef XBLASTSETTINGSDEFS_V1_H_
#define XBLASTSETTINGSDEFS_V1_H_

#include "BootEEPROM.h"
#include <stdint.h>

// Configuration parameters saved in flash
typedef struct {
    uint8_t activeBank;       // Default Flash bank to load BIOS from.
    uint8_t altBank;          // Alternative BIOS bank to boot holding black button
    uint8_t Quickboot;        // Bypass OS and load selected bank in "activeBank"
    uint8_t selectedMenuItem; // Default selected item in OS menu when booting into it.
    uint8_t fanSpeed;         // Why not
    uint8_t bootTimeout;
    uint8_t LEDColor;
    uint8_t TSOPcontrol;                // variable contains the following settings: bit0=active
    uint8_t TSOPhide;                   // Hide boot from TSOP option in icon menu when set.
    uint8_t runBankScript;              // Will execute script at BIOS bank boot.
    uint8_t runBootScript;              // Will execute script at OS boot.
    uint8_t enableVGA;                  // Display as per Frosty's VGA settings.
    uint8_t theme;                      // See Theme.c
    char    biosName512Bank[21];        // 512KB bank name. 20 characters max to properly display on LCD.
    char    biosName256Bank[21];        // 256KB bank name
    char    biosNameTSOPFullSplit0[21]; // Reserved for future use.
    char    biosNameTSOPSplit1[21];     // Reserved for future use.
    uint8_t enableNetwork;              // Gets an address when XBlast OS starts. Net flash and FTP also work without it.
    uint8_t useDHCP;                    // Self Explanatory
    uint8_t staticIP[4];                // Only useful when useDHCP is set to false.
    uint8_t staticGateway[4];           // Only useful when useDHCP is set to false.
    uint8_t staticMask[4];              // Only useful when useDHCP is set to false.
    uint8_t staticDNS1[4];              // Only useful when useDHCP is set to false.
    uint8_t staticDNS2[4];              // Only useful when useDHCP is set to false.
    uint8_t useUDMA;                    // For hard drives. 0 for PIO, a lot slower
    uint8_t screenSaver;                // Shows stars after 5 minutes without input
    uint8_t checkIPConflict;            // With DHCP: asks the network if the address is already used, takes a few seconds
    uint8_t modchip;                    // ModchipChoice, for when it isn't detected. 0xFF if saved by a version without it.
    uint8_t reserved[133];
} __attribute__((packed)) _OSsettings_V1; // For a total of 256 bytes

typedef struct {
    uint8_t enable5V;            // Flag to indicate if +5V rail should be enabled(for LCD power)
    uint8_t lcdType;             // See xblastSettingsDefs.h
    uint8_t nbLines;             // User puts 4, means 2 lines from HD44780 POV
    uint8_t lineLength;          // Should be 16 or 20 most of the time.
    uint8_t backlight;           // 7-bit value
    uint8_t contrast;            // 7-bit value
    uint8_t displayMsgBoot;      // Display text on LCD while booting
    uint8_t customTextBoot;      // Display custom text instead of default text.
    uint8_t displayBIOSNameBoot; // Display BIOS name of active bank when booting
    char    customString0[21];   // 1 of 4 strings to be displayed either when in OS or while booting.
    char    customString1[21];   // 20 characters max to properly display on LCD.
    char    customString2[21];
    char    customString3[21];
    uint8_t i2cAddress; // Only on a Modxo
    uint8_t reserved[162];
} __attribute__((packed)) _LCDsettings_V1; // For a total of 256 bytes

typedef uint8_t           _SettingsVersion;
typedef uint32_t          _CRC32SettingsValue;
typedef uint16_t          _ScriptSize;

typedef struct {
    _ScriptSize scriptSize;
#define Flash4KBSectorSizeInBytes        (4 * 1024)
#define BIOSFooterReservedSpace          0x100
#define ScriptSavedInFlashMaxSizeInBytes (Flash4KBSectorSizeInBytes - BIOSFooterReservedSpace - sizeof(_SettingsVersion) - sizeof(_OSsettings_V1) - sizeof(_LCDsettings_V1) - sizeof(EEPROMDATA) - sizeof(_ScriptSize) - sizeof(_CRC32SettingsValue))

    uint8_t scriptData[ScriptSavedInFlashMaxSizeInBytes];
} __attribute__((packed)) _scriptEntry_V1;


typedef struct {
    _SettingsVersion    settingsVersion; // Must always be first field
    _OSsettings_V1      OSsettings;
    _LCDsettings_V1     LCDsettings;
    EEPROMDATA          bakeeprom;
    _scriptEntry_V1     flashScript;
    _CRC32SettingsValue crc32Value;
} __attribute__((packed)) XBlastSettings_V1;

#endif /* XBLASTSETTINGSDEFS_V1_H_ */
