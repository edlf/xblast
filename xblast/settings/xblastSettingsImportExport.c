/*
 * xblastSettingsImportExport.c
 *
 *  Created on: Aug 11, 2016
 *      Author: cromwelldev
 */

#ifndef XBLASTSETTINGSIMPORTEXPORT_C_
#define XBLASTSETTINGSIMPORTEXPORT_C_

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

int LPCMod_ReadCFGFromHDD(_LPCmodSettings* LPCmodSettingsPtr, _settingsPtrStruct* settingsStruct) {
    FATXFILEINFO   fileinfo;
    FATXPartition* partition;
    int            res = false;
    int            dcluster;
    const char*    cfgFileName = "\\XBlast\\xblast.cfg";
    char           compareBuf[100]; // 100 character long seems acceptable
    uint8_t        i;
    bool           settingLoaded[NBTXTPARAMS];
    int            stringStartPtr = 0, stringStopPtr = 0, valueStartPtr = 0;
    int            lineLength;
    bool           CRdetected;
    uint8_t        textStringCopyLength;

    // Take what's already properly set and start from there.
    if (LPCmodSettingsPtr != &LPCmodSettings) { // Avoid useless and potentially hazardous memcpy!
        memcpy((uint8_t*)LPCmodSettingsPtr, (uint8_t*)&LPCmodSettings, sizeof(_LPCmodSettings));
    }

    partition = OpenFATXPartition(0, SECTOR_SYSTEM, SYSTEM_SIZE);
    if (partition != NULL) {
        dcluster = FATXFindDir(partition, FATX_ROOT_FAT_CLUSTER, "XBlast");
        if ((dcluster != -1) && (dcluster != 1)) {
            res = FATXFindFile(partition, (char*)cfgFileName, FATX_ROOT_FAT_CLUSTER, &fileinfo);
        }
        if (res) {

            // Initially, no setting has been loaded from txt.
            for (i = 0; i < NBTXTPARAMS; i++) {
                settingLoaded[i] = false;
            }
            if (LoadFATXFile(partition, (char*)cfgFileName, &fileinfo)) {
                while (stringStopPtr < fileinfo.fileSize && cromwellLoop()) {                             // We stay in file
                    while (stringStopPtr < fileinfo.fileSize && fileinfo.buffer[stringStopPtr] != '\n') { // While we don't hit a new line and still in file
                        stringStopPtr++;                                                                  // Move on to next character in file.
                    }
                    if (fileinfo.buffer[stringStartPtr] == '#') { // This is a comment or empty line

                        stringStartPtr = ++stringStopPtr; // Prepare to move on to next line.
                        continue;
                    }

                    // stringStartPtr is now a beginning of the line and stringStopPtr is at the end of it.
                    valueStartPtr = 0;
                    CRdetected    = stringStopPtr > stringStartPtr && fileinfo.buffer[stringStopPtr - 1] == '\r' ? 1 : 0; // Dos formatted line?
                    // Copy line in compareBuf.
                    lineLength    = stringStopPtr - CRdetected - stringStartPtr;
                    if (lineLength < 0) {
                        lineLength = 0;
                    } else if (lineLength > sizeof(compareBuf) - 1) {
                        lineLength = sizeof(compareBuf) - 1; // Longer than any valid setting, ignore the rest.
                    }
                    memcpy(compareBuf, &fileinfo.buffer[stringStartPtr], lineLength);
                    // Manually append terminating character at the end of the string
                    compareBuf[lineLength] = '\0';
                    // if(compareBuf[0] != '\0')
                    while (compareBuf[valueStartPtr] != '=' && valueStartPtr < 100 && compareBuf[valueStartPtr] != '\n' && compareBuf[valueStartPtr] != '\0') { // Search for '=' character.
                        valueStartPtr++;
                    }

                    stringStartPtr = ++stringStopPtr;                            // Prepare to move on to next line.
                    if (valueStartPtr < MINPARAMLENGTH || valueStartPtr >= 30) { // If line is not properly constructed
                        continue;
                    } else {
                        for (i = 0; i < NBTXTPARAMS; i++) {
                            if (!strncmp(compareBuf, xblastcfgstrings[i], valueStartPtr) && !settingLoaded[i]) { // Match
                                settingLoaded[i] = true;                                                         // Recurring entries not allowed.
                                valueStartPtr++;
                                if (i < IPTEXTPARAMGROUP) { // Numerical value parse
                                    if (compareBuf[valueStartPtr] >= '0' && compareBuf[valueStartPtr] <= '9') {
                                        *settingsStruct->settingsPtrArray[i] = (uint8_t)strtol(&compareBuf[valueStartPtr], NULL, 0);
                                    } else if (!strncmp(&compareBuf[valueStartPtr], "Y", 1) ||
                                               !strncmp(&compareBuf[valueStartPtr], "y", 1) ||
                                               !strncmp(&compareBuf[valueStartPtr], "T", 1) ||
                                               !strncmp(&compareBuf[valueStartPtr], "t", 1)) {
                                        *settingsStruct->settingsPtrArray[i] = 1;
                                    } else if (!strncmp(&compareBuf[valueStartPtr], "N", 1) ||
                                               !strncmp(&compareBuf[valueStartPtr], "n", 1) ||
                                               !strncmp(&compareBuf[valueStartPtr], "F", 1) ||
                                               !strncmp(&compareBuf[valueStartPtr], "f", 1)) {
                                        *settingsStruct->settingsPtrArray[i] = 0;
                                    }
                                } else if (i < TEXTPARAMGROUP) { // IP string value parse
                                    assertCorrectIPString(settingsStruct->IPsettingsPtrArray[i - IPTEXTPARAMGROUP], &compareBuf[valueStartPtr]);
                                } else if (i < SPECIALPARAMGROUP) { // Text value parse
                                    if ((stringStopPtr - valueStartPtr) >= 20) {
                                        textStringCopyLength = 20;
                                    } else {
                                        textStringCopyLength = stringStopPtr - valueStartPtr;
                                    }
                                    strncpy(settingsStruct->textSettingsPtrArray[i - TEXTPARAMGROUP], &compareBuf[valueStartPtr], textStringCopyLength);
                                    settingsStruct->textSettingsPtrArray[i - TEXTPARAMGROUP][20] = '\0';
                                } else {
                                    switch (i) {
                                    case (SPECIALPARAMGROUP):
                                    case (SPECIALPARAMGROUP + 1):
                                        if (!strcmp(&compareBuf[valueStartPtr], "BNK512")) {
                                            *settingsStruct->specialCasePtrArray[i - SPECIALPARAMGROUP] = BNK512;
                                        } else if (!strcmp(&compareBuf[valueStartPtr], "BNK256")) {
                                            *settingsStruct->specialCasePtrArray[i - SPECIALPARAMGROUP] = BNK256;
                                        } else if (!strcmp(&compareBuf[valueStartPtr], "BNKTSOPSPLIT0")) {
                                            *settingsStruct->specialCasePtrArray[i - SPECIALPARAMGROUP] = BNKTSOPSPLIT0;
                                        } else if (!strcmp(&compareBuf[valueStartPtr], "BNKTSOPSPLIT1")) {
                                            *settingsStruct->specialCasePtrArray[i - SPECIALPARAMGROUP] = BNKTSOPSPLIT1;
                                        } else if (!strcmp(&compareBuf[valueStartPtr], "BNKFULLTSOP")) {
                                            *settingsStruct->specialCasePtrArray[i - SPECIALPARAMGROUP] = BNKFULLTSOP;
                                        } else if (!strcmp(&compareBuf[valueStartPtr], "BNKOS")) {
                                            *settingsStruct->specialCasePtrArray[i - SPECIALPARAMGROUP] = BNKOS;
                                        } else {
                                            for (int bank = 0; bank < XENIUM_BANK_COUNT; bank++) {
                                                if (!strcmp(&compareBuf[valueStartPtr], xeniumBanks[bank].cfgName)) {
                                                    *settingsStruct->specialCasePtrArray[i - SPECIALPARAMGROUP] = xeniumBanks[bank].bank;
                                                }
                                            }
                                        }
                                        break;
                                    case (SPECIALPARAMGROUP + 2):
                                        if (!strncmp(&compareBuf[valueStartPtr], "Of", 2) || !strncmp(&compareBuf[valueStartPtr], "of", 2)) { // LED_OFF
                                            *settingsStruct->specialCasePtrArray[i - SPECIALPARAMGROUP] = LED_OFF;
                                        } else if (!strncmp(&compareBuf[valueStartPtr], "G", 1) || !strncmp(&compareBuf[valueStartPtr], "g", 1)) { // LED_GREEN
                                            *settingsStruct->specialCasePtrArray[i - SPECIALPARAMGROUP] = LED_GREEN;
                                        }
                                        if (!strncmp(&compareBuf[valueStartPtr], "R", 1) || !strncmp(&compareBuf[valueStartPtr], "r", 1)) { // LED_RED
                                            *settingsStruct->specialCasePtrArray[i - SPECIALPARAMGROUP] = LED_RED;
                                        }
                                        if (!strncmp(&compareBuf[valueStartPtr], "Or", 2) || !strncmp(&compareBuf[valueStartPtr], "or", 2)) { // LED_ORANGE
                                            *settingsStruct->specialCasePtrArray[i - SPECIALPARAMGROUP] = LED_ORANGE;
                                        }
                                        if (!strncmp(&compareBuf[valueStartPtr], "C", 1) || !strncmp(&compareBuf[valueStartPtr], "c", 1)) { // LED_CYCLE
                                            *settingsStruct->specialCasePtrArray[i - SPECIALPARAMGROUP] = LED_CYCLE;
                                        }
                                        break;
                                    case (SPECIALPARAMGROUP + 3):
                                        if (!strcmp(&compareBuf[valueStartPtr], "HD44780")) {
                                            *settingsStruct->specialCasePtrArray[i - SPECIALPARAMGROUP] = LCDTYPE_HD44780;
                                        } else if (!strcmp(&compareBuf[valueStartPtr], "KS0073")) {
                                            *settingsStruct->specialCasePtrArray[i - SPECIALPARAMGROUP] = LCDTYPE_KS0073;
                                        }
                                        break;
                                    } // switch(i)
                                } //! if(i < IPTEXTPARAMGROUP){
                            } // if(!strncmp(compareBuf, xblastcfgstrings[i], valueStartPtr) && !settingLoaded[i])
                        } // for(i = 0; i < NBTXTPARAMS; i++)
                    } //! if(valueStartPtr >= 30)
                } // while(stringStopPtr < fileinfo.fileSize)
                free(fileinfo.buffer);
            } // if(LoadFATXFilefixed (partition, (char *)cfgFileName, &fileinfo, fileBuf))
            else {
                CloseFATXPartition(partition);
                return 4; // Cannot open file.
            }
        } // if(res)
        else {
            CloseFATXPartition(partition);
            return 3; // Cannot file file in cluster chain map.
        }
        CloseFATXPartition(partition);
    } else {
        return 2; // Cannot open partition.
    }
    return 0; // Everything went fine.
}

// Text of the settings that aren't a number, as LPCMod_ReadCFGFromHDD reads it. NULL if the value has no text.
static const char* getSpecialCaseCFGText(const int setting, const uint8_t value) {
    switch (setting) {
    case SpecialSettingsPtrArrayIndexName_ActiveBank:
    case SpecialSettingsPtrArrayIndexName_AltBank:
        switch (value) {
        case BNK512:
            return "BNK512";
        case BNK256:
            return "BNK256";
        case BNKTSOPSPLIT0:
            return "BNKTSOPSPLIT0";
        case BNKTSOPSPLIT1:
            return "BNKTSOPSPLIT1";
        case BNKFULLTSOP:
            return "BNKFULLTSOP";
        case BNKOS:
            return "BNKOS";
        }
        if (getXeniumBank(value) != NULL) {
            return getXeniumBank(value)->cfgName;
        }
        break;
    case SpecialSettingsPtrArrayIndexName_LEDColor:
        switch (value) {
        case LED_OFF:
            return "Off";
        case LED_GREEN:
            return "Green";
        case LED_RED:
            return "Red";
        case LED_ORANGE:
            return "Orange";
        case LED_CYCLE:
            return "Cycle";
        }
        break;
    case SpecialSettingsPtrArrayIndexName_LCDType:
        switch (value) {
        case LCDTYPE_HD44780:
            return "HD44780";
        case LCDTYPE_KS0073:
            return "KS0073";
        }
        break;
    }
    return NULL;
}

// Write the current settings to xblast.cfg, in the XBlast folder of C:. Returns 0 if it worked.
int LPCMod_SaveCFGToHDD(void) {
    _settingsPtrStruct settings;
    FATXPartition*     partition;
    char               text[NBTXTPARAMS * 48]; // The longest line is 36 characters
    char*              cursor = text;
    int                folderCluster;
    bool               written;

    setCFGFileTransferPtr(&LPCmodSettings, &settings);

    for (int i = 0; i < NBTXTPARAMS; i++) {
        if (i < IPTEXTPARAMGROUP) {
            cursor += sprintf(cursor, "%s%u\n", xblastcfgstrings[i], *settings.settingsPtrArray[i]);
        } else if (i < TEXTPARAMGROUP) {
            const uint8_t* ip = settings.IPsettingsPtrArray[i - IPTEXTPARAMGROUP];
            cursor += sprintf(cursor, "%s%u.%u.%u.%u\n", xblastcfgstrings[i], ip[0], ip[1], ip[2], ip[3]);
        } else if (i < SPECIALPARAMGROUP) {
            cursor += sprintf(cursor, "%s%.20s\n", xblastcfgstrings[i], settings.textSettingsPtrArray[i - TEXTPARAMGROUP]);
        } else {
            const char* value = getSpecialCaseCFGText(i - SPECIALPARAMGROUP, *settings.specialCasePtrArray[i - SPECIALPARAMGROUP]);
            if (value != NULL) { // Loading keeps the current value of a setting that isn't in the file
                cursor += sprintf(cursor, "%s%s\n", xblastcfgstrings[i], value);
            }
        }
    }

    partition = OpenFATXPartition(0, SECTOR_SYSTEM, SYSTEM_SIZE);
    if (partition == NULL) {
        return 2; // Cannot open partition.
    }

    folderCluster = FATXMakeDir(partition, FATX_ROOT_FAT_CLUSTER, "XBlast");
    written       = folderCluster != -1 && FATXWriteFile(partition, folderCluster, "xblast.cfg", (uint8_t*)text, cursor - text);
    CloseFATXPartition(partition);

    return written ? 0 : 5; // Cannot write file.
}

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
    validateBankSettings(&LPCmodSettings);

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
            BootVgaInitializationKernelNG((CURRENT_VIDEO_MODE_DETAILS*)&vmode);
        }
    } else {
        LPCmodSettings.OSsettings.enableVGA = 0;
    }

    if (isTSOPSplitCapable() == false) {
        LPCmodSettings.OSsettings.TSOPcontrol = 0;
    }
}

#endif /* XBLASTSETTINGSIMPORTEXPORT_C_ */
