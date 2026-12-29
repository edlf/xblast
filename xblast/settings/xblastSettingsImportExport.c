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
#include "NetworkMenuActions.h"
#include "i2c.h"
#include "lib/cromwell/cromSystem.h"
#include "lpcmod_v1.h"
#include "stdlib.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/modchip/BootLCD.h"
#include "xblast/modchip/Xenium.h"
#include "xblastSettings.h"
#include <stddef.h>

#define CFG_FILE_PATH   "/XBlast/xblast.cfg"
#define MAX_TEXT_LENGTH 20 // Of the bank names and custom strings

typedef struct {
    const char* text;
    uint8_t     value;
} NamedValue;

// How the values are written in the file. The Xenium ones are in xeniumBanks.
static const NamedValue bankNames[] = {
    {       "BNK512",        BNK512},
    {       "BNK256",        BNK256},
    {"BNKTSOPSPLIT0", BNKTSOPSPLIT0},
    {"BNKTSOPSPLIT1", BNKTSOPSPLIT1},
    {  "BNKFULLTSOP",   BNKFULLTSOP},
    {        "BNKOS",         BNKOS},
};

static const NamedValue ledColorNames[] = {
    {   "Off",    LED_OFF},
    { "Green",  LED_GREEN},
    {   "Red",    LED_RED},
    {"Orange", LED_ORANGE},
    { "Cycle",  LED_CYCLE},
};

static const NamedValue lcdTypeNames[] = {
    {"HD44780", LCDTYPE_HD44780},
    { "KS0073",  LCDTYPE_KS0073},
};

#define COUNT_OF(array) (sizeof(array) / sizeof((array)[0]))

const char* xblastcfgstrings[NBTXTPARAMS] = {
    // Contains boolean values.
    "quickboot=",
    "tsopcontrol=",
    "tsophide=",
    "runbankscript=",
    "runbootscript=",
    "enablenetwork=",
    "usedhcp=",
    "enablevga=",
    "enable5v=",
    "displaybootmsg=",
    "customtextboot=",
    "displaybiosnameboot=",
    "useudma=",

    // Contains numerical values
    "bgcolor=",
    "fanspeed=",
    "boottimeout=",
    "nblines=",
    "linelength=",
    "backlight=",
    "contrast=",

    // Contains IP text strings.
    "staticip=",
    "staticgateway=",
    "staticmask=",
    "staticdns1=",
    "staticdns2=",

    // Contains text strings.
    "512kbname=",
    "256kbname=",
    "tsop0name=",
    "tsop1name=",
    "customstring0=",
    "customstring1=",
    "customstring2=",
    "customstring3=",

    // Special case.
    "activebank=",
    "altbank=",
    "ledcolor=",
    "lcdtype="};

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
        if (strcmp(text, bankNames[i].text) == 0) {
            *setting = bankNames[i].value;
        }
    }
    for (int i = 0; i < XENIUM_BANK_COUNT; i++) {
        if (strcmp(text, xeniumBanks[i].cfgName) == 0) {
            *setting = xeniumBanks[i].bank;
        }
    }
}

// The first letter is enough, except for Off and Orange
static void loadLEDColor(uint8_t* setting, const char* text) {
    for (int i = 0; i < COUNT_OF(ledColorNames); i++) {
        const char* name = ledColorNames[i].text;

        if (tolower(text[0]) == tolower(name[0]) && (name[0] != 'O' || text[1] == name[1])) {
            *setting = ledColorNames[i].value;
        }
    }
}

static void loadLCDType(uint8_t* setting, const char* text) {
    for (int i = 0; i < COUNT_OF(lcdTypeNames); i++) {
        if (strcmp(text, lcdTypeNames[i].text) == 0) {
            *setting = lcdTypeNames[i].value;
        }
    }
}

static void loadSpecialCase(int setting, uint8_t* output, const char* text) {
    switch (setting) {
    case SpecialSettingsPtrArrayIndexName_ActiveBank:
    case SpecialSettingsPtrArrayIndexName_AltBank:
        loadBank(output, text);
        break;
    case SpecialSettingsPtrArrayIndexName_LEDColor:
        loadLEDColor(output, text);
        break;
    case SpecialSettingsPtrArrayIndexName_LCDType:
        loadLCDType(output, text);
        break;
    }
}

// setting: index in xblastcfgstrings
static void loadSetting(const _settingsPtrStruct* settings, int setting, char* text) {
    if (setting < IPTEXTPARAMGROUP) {
        loadNumber(settings->settingsPtrArray[setting], text);
    } else if (setting < TEXTPARAMGROUP) {
        assertCorrectIPString(settings->IPsettingsPtrArray[setting - IPTEXTPARAMGROUP], text);
    } else if (setting < SPECIALPARAMGROUP) {
        char* output = settings->textSettingsPtrArray[setting - TEXTPARAMGROUP];

        strncpy(output, text, MAX_TEXT_LENGTH);
        output[MAX_TEXT_LENGTH] = '\0';
    } else {
        loadSpecialCase(setting - SPECIALPARAMGROUP, settings->specialCasePtrArray[setting - SPECIALPARAMGROUP], text);
    }
}

// "name=value". Only the first line of a setting counts.
static void loadLine(const _settingsPtrStruct* settings, bool isLoaded[NBTXTPARAMS], char* line) {
    char* equalSign = strchr(line, '=');

    if (line[0] == '#' || equalSign == NULL || equalSign - line < MINPARAMLENGTH) {
        return;
    }

    for (int i = 0; i < NBTXTPARAMS; i++) {
        // The end of the name can be missing
        if (isLoaded[i] == false && strncmp(line, xblastcfgstrings[i], equalSign - line) == 0) {
            isLoaded[i] = true;
            loadSetting(settings, i, equalSign + 1);
            return;
        }
    }
}

static void loadText(const _settingsPtrStruct* settings, const char* text, int size) {
    bool isLoaded[NBTXTPARAMS] = {false};
    int  end;

    for (int start = 0; start < size && cromwellLoop(); start = end + 1) {
        char line[100]; // Longer than any valid setting, the rest is ignored
        int  length;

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

int LPCMod_ReadCFGFromHDD(_LPCmodSettings* newSettings) {
    _settingsPtrStruct settings;
    FATXFILEINFO       file;
    FATXPartition*     partition;
    int                result = 0;

    // What isn't in the file stays as it is
    memcpy(newSettings, &LPCmodSettings, sizeof(LPCmodSettings));
    setCFGFileTransferPtr(newSettings, &settings);

    partition = OpenFATXPartition(0, SECTOR_SYSTEM, SYSTEM_SIZE);
    if (partition == NULL) {
        return 2;
    }

    if (FATXFindFile(partition, CFG_FILE_PATH, FATX_ROOT_FAT_CLUSTER, &file) == false) {
        result = 3;
    } else if (LoadFATXFile(partition, CFG_FILE_PATH, &file) == false) {
        result = 4;
    } else {
        loadText(&settings, (const char*)file.buffer, file.fileSize);
        free(file.buffer);
    }

    CloseFATXPartition(partition);
    return result;
}

static const char* findName(const NamedValue* names, int count, uint8_t value) {
    for (int i = 0; i < count; i++) {
        if (names[i].value == value) {
            return names[i].text;
        }
    }
    return NULL;
}

// Text of the settings that aren't a number, as LPCMod_ReadCFGFromHDD reads it. NULL if the value has no text.
static const char* getSpecialCaseCFGText(const int setting, const uint8_t value) {
    switch (setting) {
    case SpecialSettingsPtrArrayIndexName_ActiveBank:
    case SpecialSettingsPtrArrayIndexName_AltBank:
        if (getXeniumBank(value) != NULL) {
            return getXeniumBank(value)->cfgName;
        }
        return findName(bankNames, COUNT_OF(bankNames), value);
    case SpecialSettingsPtrArrayIndexName_LEDColor:
        return findName(ledColorNames, COUNT_OF(ledColorNames), value);
    case SpecialSettingsPtrArrayIndexName_LCDType:
        return findName(lcdTypeNames, COUNT_OF(lcdTypeNames), value);
    }
    return NULL;
}

bool getCFGLine(const _settingsPtrStruct* settings, int setting, char line[CFG_LINE_SIZE]) {
    const char* name = xblastcfgstrings[setting];

    if (setting < IPTEXTPARAMGROUP) {
        sprintf(line, "%s%u", name, *settings->settingsPtrArray[setting]);
    } else if (setting < TEXTPARAMGROUP) {
        const uint8_t* ip = settings->IPsettingsPtrArray[setting - IPTEXTPARAMGROUP];
        sprintf(line, "%s%u.%u.%u.%u", name, ip[0], ip[1], ip[2], ip[3]);
    } else if (setting < SPECIALPARAMGROUP) {
        sprintf(line, "%s%.20s", name, settings->textSettingsPtrArray[setting - TEXTPARAMGROUP]);
    } else {
        const char* value = getSpecialCaseCFGText(setting - SPECIALPARAMGROUP, *settings->specialCasePtrArray[setting - SPECIALPARAMGROUP]);

        sprintf(line, "%s%s", name, value != NULL ? value : "Error!");
        return value != NULL;
    }
    return true;
}

int LPCMod_SaveCFGToHDD(void) {
    _settingsPtrStruct settings;
    FATXPartition*     partition;
    char               text[NBTXTPARAMS * CFG_LINE_SIZE];
    char*              cursor = text;
    int                folderCluster;
    bool               written;

    setCFGFileTransferPtr(&LPCmodSettings, &settings);

    for (int i = 0; i < NBTXTPARAMS; i++) {
        char line[CFG_LINE_SIZE];

        if (getCFGLine(&settings, i, line)) { // Loading keeps the current value of a setting that isn't in the file
            cursor += sprintf(cursor, "%s\n", line);
        }
    }

    partition = OpenFATXPartition(0, SECTOR_SYSTEM, SYSTEM_SIZE);
    if (partition == NULL) {
        return 2;
    }

    folderCluster = FATXMakeDir(partition, FATX_ROOT_FAT_CLUSTER, "XBlast");
    written       = folderCluster != -1 && FATXWriteFile(partition, folderCluster, "xblast.cfg", (uint8_t*)text, cursor - text);
    CloseFATXPartition(partition);

    return written ? 0 : 5;
}

// In the same order as xblastcfgstrings
void setCFGFileTransferPtr(_LPCmodSettings* tempLPCmodSettings, _settingsPtrStruct* settingsStruct) {
    int i                                     = 0;
    // Boolean values
    settingsStruct->settingsPtrArray[i++]     = &(tempLPCmodSettings->OSsettings.Quickboot);
    settingsStruct->settingsPtrArray[i++]     = &(tempLPCmodSettings->OSsettings.TSOPcontrol);
    settingsStruct->settingsPtrArray[i++]     = &(tempLPCmodSettings->OSsettings.TSOPhide);
    settingsStruct->settingsPtrArray[i++]     = &(tempLPCmodSettings->OSsettings.runBankScript);
    settingsStruct->settingsPtrArray[i++]     = &(tempLPCmodSettings->OSsettings.runBootScript);
    settingsStruct->settingsPtrArray[i++]     = &(tempLPCmodSettings->OSsettings.enableNetwork);
    settingsStruct->settingsPtrArray[i++]     = &(tempLPCmodSettings->OSsettings.useDHCP);
    settingsStruct->settingsPtrArray[i++]     = &(tempLPCmodSettings->OSsettings.enableVGA);
    settingsStruct->settingsPtrArray[i++]     = &(tempLPCmodSettings->LCDsettings.enable5V);
    settingsStruct->settingsPtrArray[i++]     = &(tempLPCmodSettings->LCDsettings.displayMsgBoot);
    settingsStruct->settingsPtrArray[i++]     = &(tempLPCmodSettings->LCDsettings.customTextBoot);
    settingsStruct->settingsPtrArray[i++]     = &(tempLPCmodSettings->LCDsettings.displayBIOSNameBoot);
    settingsStruct->settingsPtrArray[i++]     = &(tempLPCmodSettings->OSsettings.useUDMA);

    // Numerical values
    settingsStruct->settingsPtrArray[i++]     = &(tempLPCmodSettings->OSsettings.backgroundColorPreset);
    settingsStruct->settingsPtrArray[i++]     = &(tempLPCmodSettings->OSsettings.fanSpeed);
    settingsStruct->settingsPtrArray[i++]     = &(tempLPCmodSettings->OSsettings.bootTimeout);
    settingsStruct->settingsPtrArray[i++]     = &(tempLPCmodSettings->LCDsettings.nbLines);
    settingsStruct->settingsPtrArray[i++]     = &(tempLPCmodSettings->LCDsettings.lineLength);
    settingsStruct->settingsPtrArray[i++]     = &(tempLPCmodSettings->LCDsettings.backlight);
    settingsStruct->settingsPtrArray[i++]     = &(tempLPCmodSettings->LCDsettings.contrast);

    i                                         = 0;
    settingsStruct->IPsettingsPtrArray[i++]   = tempLPCmodSettings->OSsettings.staticIP;
    settingsStruct->IPsettingsPtrArray[i++]   = tempLPCmodSettings->OSsettings.staticGateway;
    settingsStruct->IPsettingsPtrArray[i++]   = tempLPCmodSettings->OSsettings.staticMask;
    settingsStruct->IPsettingsPtrArray[i++]   = tempLPCmodSettings->OSsettings.staticDNS1;
    settingsStruct->IPsettingsPtrArray[i++]   = tempLPCmodSettings->OSsettings.staticDNS2;

    i                                         = 0;
    settingsStruct->textSettingsPtrArray[i++] = tempLPCmodSettings->OSsettings.biosName512Bank;
    settingsStruct->textSettingsPtrArray[i++] = tempLPCmodSettings->OSsettings.biosName256Bank;
    settingsStruct->textSettingsPtrArray[i++] = tempLPCmodSettings->OSsettings.biosNameTSOPFullSplit0;
    settingsStruct->textSettingsPtrArray[i++] = tempLPCmodSettings->OSsettings.biosNameTSOPSplit1;
    settingsStruct->textSettingsPtrArray[i++] = tempLPCmodSettings->LCDsettings.customString0;
    settingsStruct->textSettingsPtrArray[i++] = tempLPCmodSettings->LCDsettings.customString1;
    settingsStruct->textSettingsPtrArray[i++] = tempLPCmodSettings->LCDsettings.customString2;
    settingsStruct->textSettingsPtrArray[i++] = tempLPCmodSettings->LCDsettings.customString3;

    i                                         = 0;
    settingsStruct->specialCasePtrArray[i++]  = &(tempLPCmodSettings->OSsettings.activeBank);
    settingsStruct->specialCasePtrArray[i++]  = &(tempLPCmodSettings->OSsettings.altBank);
    settingsStruct->specialCasePtrArray[i++]  = &(tempLPCmodSettings->OSsettings.LEDColor);
    settingsStruct->specialCasePtrArray[i++]  = &(tempLPCmodSettings->LCDsettings.lcdType);
}

void importNewSettingsFromCFGLoad(_LPCmodSettings* newSettings) {
    uint8_t vgaAlreadyset = LPCmodSettings.OSsettings.enableVGA;

    memcpy(&LPCmodSettings, newSettings, sizeof(_LPCmodSettings));
    validateSettings(&LPCmodSettings);

    // The file can hold anything, never stop the fan.
    if (LPCmodSettings.OSsettings.fanSpeed < 10) {
        LPCmodSettings.OSsettings.fanSpeed = 10;
    } else if (LPCmodSettings.OSsettings.fanSpeed > 100) {
        LPCmodSettings.OSsettings.fanSpeed = 100;
    }
    I2CSetFanSpeed(LPCmodSettings.OSsettings.fanSpeed);
    initialSetLED(LPCmodSettings.OSsettings.LEDColor);
    // Stuff to do right after loading persistent settings from file.
    if (isLCDSupported()) {
        assertInitLCD(); // Function in charge of checking if a init of LCD is needed.
    }

    if (isFrostySupport()) {
        if ((vgaAlreadyset > 0) != (LPCmodSettings.OSsettings.enableVGA > 0)) {
            initVideo();
        }
    } else {
        LPCmodSettings.OSsettings.enableVGA = 0;
    }

    if (isTSOPSplitCapable() == false) {
        LPCmodSettings.OSsettings.TSOPcontrol = 0;
    }
}
