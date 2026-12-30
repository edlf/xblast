// SPDX-License-Identifier: GPL-2.0-or-later

#include "SystemMenuActions.h"
#include "BootEEPROM.h"
#include "MenuActions.h"
#include "TextMenu.h"
#include "i2c.h"
#include "lib/cromwell/cromString.h"
#include "string.h"
#include "video.h"
#include "xblast/menu/misc/ConfirmDialog.h"
#include "xblast/settings/xblastSettingsDefs.h"

void toggleBGColor(void* itemStr) {
    if (LPCmodSettings.OSsettings.backgroundColorPreset == 0) {
        LPCmodSettings.OSsettings.backgroundColorPreset = 1;
    } else {
        LPCmodSettings.OSsettings.backgroundColorPreset = 0;
    }

    BootVideoUpdateBackgroundColor();
    // Screen will be refreched in TextMenu main routine.
    bgColorString((char*)itemStr);
}

void bgColorString(char* stringOut) {
    // String enum for BACKGROUND COLOR
    static const char* const BackgroundColor[] = {
        "Blue",
        "Purple"};

    if (stringOut == NULL) {
        return;
    }

    strcpy(stringOut, BackgroundColor[LPCmodSettings.OSsettings.backgroundColorPreset]);
}

void incrementFanSpeed(void* itemStr) {
    if (LPCmodSettings.OSsettings.fanSpeed < 99) { // Logic
        LPCmodSettings.OSsettings.fanSpeed += 2;   // Actual value range of PIC is from 0 to 50 which maps to 0 to 100 here.
    }
    if (LPCmodSettings.OSsettings.fanSpeed % 2) { // Failsafe in the near-impossible event that the value of fanSpeed would be odd.
        LPCmodSettings.OSsettings.fanSpeed -= 1;
    }
    sprintf(itemStr, "%d%%", LPCmodSettings.OSsettings.fanSpeed);
    I2CSetFanSpeed(LPCmodSettings.OSsettings.fanSpeed); // Send new speed to PIC
}

void toggleUDMA(void* itemStr) {
    LPCmodSettings.OSsettings.useUDMA = LPCmodSettings.OSsettings.useUDMA ? 0 : 1;
    setMenuToggleText(itemStr, LPCmodSettings.OSsettings.useUDMA);
}

void decrementFanSpeed(void* itemStr) {
    if (LPCmodSettings.OSsettings.fanSpeed > 11) { // For now, I won't allow anyone to set their fan below 10% speed. Come on...
        LPCmodSettings.OSsettings.fanSpeed -= 2;
    }
    if (LPCmodSettings.OSsettings.fanSpeed % 2) { // Failsafe in the near-impossible event that the value of fanSpeed would be odd.
        LPCmodSettings.OSsettings.fanSpeed += 1;
    }
    sprintf(itemStr, "%d%%", LPCmodSettings.OSsettings.fanSpeed);
    I2CSetFanSpeed(LPCmodSettings.OSsettings.fanSpeed); // Send new speed to PIC
}

static void changeGameRegion(char* itemStr, EEPROM_XBERegion region) {
    if (setGameRegionValue(region) == false) {
        UiHeader("Game region not changed");
        printk("\nThe EEPROM is damaged. Restore or fix it first.");
        UIFooter();
    }
    strcpy(itemStr, getGameRegionText(getGameRegionValue(&eeprom)));
}

void incrementGameRegion(void* itemStr) {
    if (ConfirmDialogOnce("Confirm change Game region?")) {
        switch (getGameRegionValue(&eeprom)) {
        case EEPROM_XBERegionNorthAmerica:
            changeGameRegion(itemStr, EEPROM_XBERegionJapan);
            break;
        case EEPROM_XBERegionJapan:
            changeGameRegion(itemStr, EEPROM_XBERegionEuropeAustralia);
            break;
        default:
            changeGameRegion(itemStr, EEPROM_XBERegionNorthAmerica);
            break;
        }
    }
}

void decrementGameRegion(void* itemStr) {
    if (ConfirmDialogOnce("Confirm change Game region?")) {
        switch (getGameRegionValue(&eeprom)) {
        case EEPROM_XBERegionNorthAmerica:
            changeGameRegion(itemStr, EEPROM_XBERegionEuropeAustralia);
            break;
        case EEPROM_XBERegionEuropeAustralia:
            changeGameRegion(itemStr, EEPROM_XBERegionJapan);
            break;
        default:
            changeGameRegion(itemStr, EEPROM_XBERegionNorthAmerica);
            break;
        }
    }
}

void incrementDVDRegion(void* itemStr) {
    if (eeprom.DVDPlaybackKitZone[0] < 8) {
        eeprom.DVDPlaybackKitZone[0] += 1;
    }
    strcpy(itemStr, getDVDRegionText(eeprom.DVDPlaybackKitZone[0]));
    EepromCRC(eeprom.Checksum3, eeprom.TimeZoneBias, 0x5b);
}

void decrementDVDRegion(void* itemStr) {
    if (eeprom.DVDPlaybackKitZone[0] > 0) {
        eeprom.DVDPlaybackKitZone[0] -= 1;
    }
    strcpy(itemStr, getDVDRegionText(eeprom.DVDPlaybackKitZone[0]));
    EepromCRC(eeprom.Checksum3, eeprom.TimeZoneBias, 0x5b);
}
