// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * xblastSettingsImportExport.c
 *
 *  Created on: Aug 11, 2016
 *      Author: cromwelldev
 */

#include "xblastSettingsImportExport.h"
#include "BootFATX.h"
#include "BootVideo.h"
#include "LEDMenuActions.h"
#include "ModchipRegisters.h"
#include "NetworkMenuActions.h"
#include "i2c.h"
#include "lib/misc/backgroundTasks.h"
#include "stdlib.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/modchip/BootLCD.h"
#include "xblast/modchip/ModchipBanks.h"
#include "xblastSettings.h"
#include <stddef.h>

#define CFG_FILE_PATH   "/XBlast/xblast.cfg"
#define MIN_NAME_LENGTH 7

// How the banks are written in the file. The ones of a Xenium or a Modxo are in UserBank.
static const struct {
    const char* name;
    uint8_t     bank;
} bankNames[] = {
    {       "BNK512",        BNK512},
    {       "BNK256",        BNK256},
    {"BNKTSOPSPLIT0", BNKTSOPSPLIT0},
    {"BNKTSOPSPLIT1", BNKTSOPSPLIT1},
    {  "BNKFULLTSOP",   BNKFULLTSOP},
    {        "BNKOS",         BNKOS},
};

#define COUNT_OF(array) (sizeof(array) / sizeof((array)[0]))

// The load functions below keep the current value if the text isn't a valid one

static void loadNumber(uint8_t* setting, const char* text) {
    if (text[0] >= '0' && text[0] <= '9') {
        *setting = (uint8_t)strtol(text, NULL, 0);
        return;
    }

    switch (tolower(text[0])) {
    case 'y': // Yes
    case 't': // True
        *setting = 1;
        break;
    case 'n': // No
    case 'f': // False
        *setting = 0;
        break;
    }
}

static void loadBank(uint8_t* setting, const char* text) {
    for (int i = 0; i < COUNT_OF(bankNames); i++) {
        if (strcmp(text, bankNames[i].name) == 0) {
            *setting = bankNames[i].bank;
        }
    }
    if (findUserBankByCFGName(text) != NULL) {
        *setting = findUserBankByCFGName(text)->bank;
    }
}

// The first letter is enough, except for Off and Orange
static void loadLEDColor(uint8_t* setting, const char* text) {
    for (int color = LED_OFF; color <= LED_CYCLE; color++) {
        const char* name = getLEDColorName(color);

        if (tolower(text[0]) == tolower(name[0]) && (name[0] != 'O' || text[1] == name[1])) {
            *setting = color;
        }
    }
}

static void loadLCDType(uint8_t* setting, const char* text) {
    for (int type = LCDTYPE_HD44780; type < LCDTYPE_COUNT; type++) {
        if (strcmp(text, getLCDTypeName(type)) == 0) {
            *setting = type;
        }
    }
}

static void loadTheme(uint8_t* setting, const char* text) {
    for (int theme = 0; theme < THEME_COUNT; theme++) {
        if (strcmp(text, getThemeName(theme)) == 0) {
            *setting = theme;
        }
    }
}

static void loadModchip(uint8_t* setting, const char* text) {
    for (int choice = 0; choice < ModchipChoice_COUNT; choice++) {
        if (strcmp(text, getModchipChoiceName(choice)) == 0) {
            *setting = choice;
        }
    }
}

static void loadText(char* setting, const char* text) {
    strncpy(setting, text, SETTING_TEXT_LENGTH);
    setting[SETTING_TEXT_LENGTH] = '\0';
}

static void loadSetting(XBlastSettings* settings, int setting, const char* text) {
    void* value = getSetting(settings, setting);

    switch (settingInfos[setting].kind) {
    case SettingKind_Number:
    case SettingKind_Hex:
        loadNumber(value, text);
        break;
    case SettingKind_IPAddress:
        readIPAddress(value, text);
        break;
    case SettingKind_Text:
        loadText(value, text);
        break;
    case SettingKind_Bank:
        loadBank(value, text);
        break;
    case SettingKind_LEDColor:
        loadLEDColor(value, text);
        break;
    case SettingKind_LCDType:
        loadLCDType(value, text);
        break;
    case SettingKind_Theme:
        loadTheme(value, text);
        break;
    case SettingKind_Modchip:
        loadModchip(value, text);
        break;
    }
}

// "name=value". Only the first line of a setting counts.
static void loadLine(XBlastSettings* settings, bool isLoaded[SETTING_COUNT], const char* line) {
    const char* equalSign = strchr(line, '=');

    if (line[0] == '#' || equalSign == NULL || equalSign - line < MIN_NAME_LENGTH) {
        return;
    }

    for (int i = 0; i < SETTING_COUNT; i++) {
        // The end of the name can be missing
        if (isLoaded[i] == false && strncmp(line, settingInfos[i].name, equalSign - line) == 0) {
            isLoaded[i] = true;
            loadSetting(settings, i, equalSign + 1);
            return;
        }
    }
}

static void loadFile(XBlastSettings* settings, const char* text, int size) {
    bool isLoaded[SETTING_COUNT] = {false};
    int  end;

    for (int start = 0; start < size; start = end + 1) {
        char line[100]; // Longer than any valid setting, the rest is ignored
        int  length;

        runBackgroundTasks();
        end = start;
        while (end < size && text[end] != '\n') {
            end++;
        }

        length = end - start;
        if (length > 0 && text[end - 1] == '\r') { // Made with Windows
            length--;
        }
        if (length > sizeof(line) - 1) {
            length = sizeof(line) - 1;
        }
        memcpy(line, &text[start], length);
        line[length] = '\0';
        loadLine(settings, isLoaded, line);
    }
}

CFGResult readSettingsFile(XBlastSettings* newSettings) {
    FATXFILEINFO   file;
    FATXPartition* partition;
    CFGResult      result = CFGResult_OK;

    // What isn't in the file stays as it is
    memcpy(newSettings, &xblastSettings, sizeof(xblastSettings));

    partition = OpenFATXPartition(0, SECTOR_SYSTEM, SYSTEM_SIZE);
    if (partition == NULL) {
        return CFGResult_NoPartition;
    }

    if (FATXFindFile(partition, CFG_FILE_PATH, FATX_ROOT_FAT_CLUSTER, &file) == false) {
        result = CFGResult_NoFile;
    } else if (LoadFATXFile(partition, CFG_FILE_PATH, &file) == false) {
        result = CFGResult_ReadError;
    } else {
        loadFile(newSettings, (const char*)file.buffer, file.fileSize);
        free(file.buffer);
    }

    CloseFATXPartition(partition);
    return result;
}

// As loadBank() reads it. NULL if there's no such bank.
static const char* getBankCFGName(uint8_t bank) {
    if (findUserBank(bank) != NULL) {
        return findUserBank(bank)->cfgName;
    }
    for (int i = 0; i < COUNT_OF(bankNames); i++) {
        if (bankNames[i].bank == bank) {
            return bankNames[i].name;
        }
    }
    return NULL;
}

bool getCFGLine(XBlastSettings* settings, int setting, char line[CFG_LINE_SIZE]) {
    const char*    name  = settingInfos[setting].name;
    const uint8_t* value = getSetting(settings, setting);
    const char*    valueName;

    switch (settingInfos[setting].kind) {
    case SettingKind_Number:
        sprintf(line, "%s%u", name, value[0]);
        return true;
    case SettingKind_Hex:
        sprintf(line, "%s0x%02X", name, value[0]);
        return true;
    case SettingKind_IPAddress:
        sprintf(line, "%s%u.%u.%u.%u", name, value[0], value[1], value[2], value[3]);
        return true;
    case SettingKind_Text:
        sprintf(line, "%s%.20s", name, (const char*)value);
        return true;
    case SettingKind_Bank:
        valueName = getBankCFGName(value[0]);
        break;
    case SettingKind_LEDColor:
        valueName = getLEDColorName(value[0]);
        break;
    case SettingKind_LCDType:
        valueName = getLCDTypeName(value[0]);
        break;
    case SettingKind_Theme:
        valueName = getThemeName(value[0]);
        break;
    case SettingKind_Modchip:
        valueName = getModchipChoiceName(value[0]);
        break;
    default:
        valueName = NULL;
        break;
    }

    sprintf(line, "%s%s", name, valueName != NULL ? valueName : "Error!");
    return valueName != NULL;
}

CFGResult saveSettingsFile(void) {
    FATXPartition* partition;
    char           text[SETTING_COUNT * CFG_LINE_SIZE];
    char*          cursor = text;
    int            folderCluster;
    bool           written;

    for (int i = 0; i < SETTING_COUNT; i++) {
        char line[CFG_LINE_SIZE];

        if (getCFGLine(&xblastSettings, i, line)) { // Loading keeps the current value of a setting that isn't in the file
            cursor += sprintf(cursor, "%s\n", line);
        }
    }

    partition = OpenFATXPartition(0, SECTOR_SYSTEM, SYSTEM_SIZE);
    if (partition == NULL) {
        return CFGResult_NoPartition;
    }

    folderCluster = FATXMakeDir(partition, FATX_ROOT_FAT_CLUSTER, "XBlast");
    written       = folderCluster != -1 && FATXWriteFile(partition, folderCluster, "xblast.cfg", (uint8_t*)text, cursor - text);
    CloseFATXPartition(partition);

    return written ? CFGResult_OK : CFGResult_WriteError;
}

void importNewSettingsFromCFGLoad(const XBlastSettings* newSettings) {
    uint8_t vgaAlreadyset = xblastSettings.OSsettings.enableVGA;

    memcpy(&xblastSettings, newSettings, sizeof(XBlastSettings));
    validateSettings(&xblastSettings);

    xblastSettings.OSsettings.fanSpeed = limitFanSpeed(xblastSettings.OSsettings.fanSpeed); // The file can hold anything
    smcSetFanSpeed(xblastSettings.OSsettings.fanSpeed);
    initialSetLED(xblastSettings.OSsettings.LEDColor);
    // Stuff to do right after loading persistent settings from file.
    if (isLCDSupported()) {
        reloadLCDSettings();
    }

    if (isFrostySupport()) {
        if ((vgaAlreadyset > 0) != (xblastSettings.OSsettings.enableVGA > 0)) {
            initVideo();
        }
    } else {
        xblastSettings.OSsettings.enableVGA = 0;
    }

    if (isTSOPSplitCapable() == false) {
        xblastSettings.OSsettings.TSOPcontrol = 0;
    }
}
