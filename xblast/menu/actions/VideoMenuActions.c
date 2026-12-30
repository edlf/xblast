// SPDX-License-Identifier: GPL-2.0-or-later

#include "VideoMenuActions.h"
#include "BootEEPROM.h"
#include "BootVideo.h"
#include "MenuActions.h"
#include "TextMenu.h"
#include "string.h"

static void changeVideoStandard(char* text, int direction) {
    static const uint32_t standards[] = {EEPROM_VideoStandardNTSC_M, EEPROM_VideoStandardNTSC_J, EEPROM_VideoStandardPAL_I};
    uint32_t              standard;

    memcpy(&standard, eeprom.VideoStandard, sizeof(standard));
    standard = getNextChoice(standards, sizeof(standards) / sizeof(standards[0]), standard, direction);
    EepromSetVideoStandard(standard);
    strcpy(text, getVideoStandardText(standard));
}

void incrementVideoStandard(void* itemStr) {
    changeVideoStandard(itemStr, 1);
}

void decrementVideoStandard(void* itemStr) {
    changeVideoStandard(itemStr, -1);
}

static void changeVideoFormat(char* text, int direction) {
    static const uint32_t formats[] = {EEPROM_VidScreenFullScreen, EEPROM_VidScreenWidescreen, EEPROM_VidScreenLetterbox};
    uint32_t              format    = EEPROM_VidScreenFullScreen;

    if (eeprom.VideoFlags[2] & EEPROM_VidScreenWidescreen) {
        format = EEPROM_VidScreenWidescreen;
    } else if (eeprom.VideoFlags[2] & EEPROM_VidScreenLetterbox) {
        format = EEPROM_VidScreenLetterbox;
    }
    format = getNextChoice(formats, sizeof(formats) / sizeof(formats[0]), format, direction);
    EepromSetVideoFormat(format);
    strcpy(text, getScreenFormatText(format));
}

void incrementVideoformat(void* itemStr) {
    changeVideoFormat(itemStr, 1);
}

void decrementVideoformat(void* itemStr) {
    changeVideoFormat(itemStr, -1);
}

static void toggleResolution(void* itemStr, uint8_t flag) {
    eeprom.VideoFlags[2] ^= flag;
    updateUserChecksum(&eeprom);
    setMenuToggleText(itemStr, eeprom.VideoFlags[2] & flag);
}

void toggle480p(void* itemStr) {
    toggleResolution(itemStr, EEPROM_VidResolutionEnable480p);
}

void toggle720p(void* itemStr) {
    toggleResolution(itemStr, EEPROM_VidResolutionEnable720p);
}

void toggle1080i(void* itemStr) {
    toggleResolution(itemStr, EEPROM_VidResolutionEnable1080i);
}

void toggleVGA(void* itemStr) {
    if (LPCmodSettings.OSsettings.enableVGA) {
        LPCmodSettings.OSsettings.enableVGA = 0;
    } else {
        LPCmodSettings.OSsettings.enableVGA = 1;
    }

    initVideo();

    setMenuToggleText(itemStr, LPCmodSettings.OSsettings.enableVGA);
}
