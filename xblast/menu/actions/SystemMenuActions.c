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

static void updateFanSpeed(char* text) {
    sprintf(text, "%d%%", LPCmodSettings.OSsettings.fanSpeed);
    I2CSetFanSpeed(LPCmodSettings.OSsettings.fanSpeed); // Send new speed to PIC
}

void incrementFanSpeed(void* itemStr) {
    if (LPCmodSettings.OSsettings.fanSpeed < 99) { // Logic
        LPCmodSettings.OSsettings.fanSpeed += 2;   // Actual value range of PIC is from 0 to 50 which maps to 0 to 100 here.
    }
    if (LPCmodSettings.OSsettings.fanSpeed % 2) { // Failsafe in the near-impossible event that the value of fanSpeed would be odd.
        LPCmodSettings.OSsettings.fanSpeed -= 1;
    }
    updateFanSpeed(itemStr);
}

void decrementFanSpeed(void* itemStr) {
    if (LPCmodSettings.OSsettings.fanSpeed > 11) { // For now, I won't allow anyone to set their fan below 10% speed. Come on...
        LPCmodSettings.OSsettings.fanSpeed -= 2;
    }
    if (LPCmodSettings.OSsettings.fanSpeed % 2) { // Failsafe in the near-impossible event that the value of fanSpeed would be odd.
        LPCmodSettings.OSsettings.fanSpeed += 1;
    }
    updateFanSpeed(itemStr);
}

void toggleUDMA(void* itemStr) {
    LPCmodSettings.OSsettings.useUDMA = LPCmodSettings.OSsettings.useUDMA ? 0 : 1;
    setMenuToggleText(itemStr, LPCmodSettings.OSsettings.useUDMA);
}

static void changeGameRegion(char* text, int direction) {
    static const uint32_t regions[] = {EEPROM_XBERegionNorthAmerica, EEPROM_XBERegionJapan, EEPROM_XBERegionEuropeAustralia};
    uint32_t              region;

    if (ConfirmDialogOnce("Confirm change Game region?") == false) {
        return;
    }

    region = getNextChoice(regions, sizeof(regions) / sizeof(regions[0]), getGameRegionValue(&eeprom), direction);
    if (setGameRegionValue(region) == false) {
        UiHeader("Game region not changed");
        printk("\nThe EEPROM is damaged. Restore or fix it first.");
        UIFooter();
    }
    strcpy(text, getGameRegionText(getGameRegionValue(&eeprom)));
}

void incrementGameRegion(void* itemStr) {
    changeGameRegion(itemStr, 1);
}

void decrementGameRegion(void* itemStr) {
    changeGameRegion(itemStr, -1);
}

static void updateDVDRegion(char* text) {
    strcpy(text, getDVDRegionText(eeprom.DVDPlaybackKitZone[0]));
    updateUserChecksum(&eeprom);
}

void incrementDVDRegion(void* itemStr) {
    if (eeprom.DVDPlaybackKitZone[0] < EEPROM_DVDRegionAirlines) {
        eeprom.DVDPlaybackKitZone[0] += 1;
    }
    updateDVDRegion(itemStr);
}

void decrementDVDRegion(void* itemStr) {
    if (eeprom.DVDPlaybackKitZone[0] > 0) {
        eeprom.DVDPlaybackKitZone[0] -= 1;
    }
    updateDVDRegion(itemStr);
}
