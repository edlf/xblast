// SPDX-License-Identifier: GPL-2.0-or-later

#include "SystemMenuActions.h"
#include "BootEEPROM.h"
#include "BootVideo.h"
#include "MenuActions.h"
#include "TextMenu.h"
#include "i2c.h"
#include "lib/misc/print.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/menu/misc/ConfirmDialog.h"
#include "xblast/settings/xblastSettingsDefs.h"

static void changeTheme(int direction, char* text) {
    uint8_t* theme = &xblastSettings.OSsettings.theme;

    *theme         = (*theme + direction + THEME_COUNT) % THEME_COUNT;
    strcpy(text, getTheme()->name);
}

void nextTheme(void* itemStr) {
    changeTheme(1, itemStr);
}

void previousTheme(void* itemStr) {
    changeTheme(-1, itemStr);
}

static void updateFanSpeed(char* text) {
    sprintf(text, "%d%%", xblastSettings.OSsettings.fanSpeed);
    smcSetFanSpeed(xblastSettings.OSsettings.fanSpeed); // Send new speed to PIC
}

void incrementFanSpeed(void* itemStr) {
    if (xblastSettings.OSsettings.fanSpeed < 99) { // Logic
        xblastSettings.OSsettings.fanSpeed += 2;   // Actual value range of PIC is from 0 to 50 which maps to 0 to 100 here.
    }
    if (xblastSettings.OSsettings.fanSpeed % 2) { // Failsafe in the near-impossible event that the value of fanSpeed would be odd.
        xblastSettings.OSsettings.fanSpeed -= 1;
    }
    updateFanSpeed(itemStr);
}

void decrementFanSpeed(void* itemStr) {
    if (xblastSettings.OSsettings.fanSpeed > 11) { // For now, I won't allow anyone to set their fan below 10% speed. Come on...
        xblastSettings.OSsettings.fanSpeed -= 2;
    }
    if (xblastSettings.OSsettings.fanSpeed % 2) { // Failsafe in the near-impossible event that the value of fanSpeed would be odd.
        xblastSettings.OSsettings.fanSpeed += 1;
    }
    updateFanSpeed(itemStr);
}

void getModchipChoiceText(char* text) {
    const uint8_t choice = xblastSettings.OSsettings.modchip;
    const char*   state  = "";

    if (choice != getTriedModchipChoice()) {
        state = " (after a restart)";
    } else if (isModchipChoiceUsed(choice) == false) {
        state = " (not found)";
    }
    sprintf(text, "%s%s", getModchipChoiceName(choice), state);
}

static void changeModchip(int direction, char* text) {
    uint8_t* choice = &xblastSettings.OSsettings.modchip;

    *choice         = (*choice + direction + ModchipChoice_COUNT) % ModchipChoice_COUNT;
    getModchipChoiceText(text);
}

void nextModchip(void* itemStr) {
    changeModchip(1, itemStr);
}

void previousModchip(void* itemStr) {
    changeModchip(-1, itemStr);
}

void toggleUDMA(void* itemStr) {
    xblastSettings.OSsettings.useUDMA = xblastSettings.OSsettings.useUDMA ? 0 : 1;
    setMenuToggleText(itemStr, xblastSettings.OSsettings.useUDMA);
}

void toggleScreenSaver(void* itemStr) {
    xblastSettings.OSsettings.screenSaver = xblastSettings.OSsettings.screenSaver ? 0 : 1;
    setMenuToggleText(itemStr, xblastSettings.OSsettings.screenSaver);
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
