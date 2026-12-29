// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * xblastSettings.c
 *
 *  Created on: Aug 11, 2016
 *      Author: cromwelldev
 */

#include "xblastSettings.h"
#include "LEDMenuActions.h"
#include "config.h"
#include "drivers/usb/sys/xpad.h"
#include "i2c.h"
#include "lpcmod_v1.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/modchip/BootLPCMod.h"
#include "xblast/modchip/Xenium.h"

#include "xblastSettingsDefs.h"

#define DEFAULT_FANSPEED 20

// Sets default values to most important settings.
void populateSettingsStructWithDefault(_LPCmodSettings* inout) {
    memset(inout, 0xFF, sizeof(_LPCmodSettings));

    inout->settingsVersion = CurrentSettingsVersionNumber;

    if (isXBlastCompatible()) {
        inout->OSsettings.activeBank = BNK512;
    } else if (isXenium()) {
        inout->OSsettings.activeBank = BNKOS; // Until the user picks one, there is no way to tell which banks have a BIOS
    } else {
        inout->OSsettings.activeBank = NOBNKID;
    }
    inout->OSsettings.altBank          = BNKOS;
    inout->OSsettings.Quickboot        = 0;
    inout->OSsettings.selectedMenuItem = BNK512;
    inout->OSsettings.fanSpeed         = DEFAULT_FANSPEED;
    inout->OSsettings.bootTimeout      = BOOT_TIMEWAIT;
    inout->OSsettings.LEDColor         = LED_GREEN; // Set for next boot
    inout->OSsettings.TSOPcontrol      = 0;
    inout->OSsettings.TSOPhide         = 0;
    inout->OSsettings.runBankScript    = 0;
    inout->OSsettings.runBootScript    = 0;
#ifdef DEFAULT_ENABLE_VGA
    inout->OSsettings.enableVGA = 1;
#else
    inout->OSsettings.enableVGA = 0;
#endif
    switch (fSpecialEdition) {
    case MODCHIP_ID_V1_PRE_EDITION:
        inout->OSsettings.backgroundColorPreset = 1;
        break;
    default:
        inout->OSsettings.backgroundColorPreset = 0;
        break;
    }
    inout->OSsettings.enableNetwork        = 1;
    inout->OSsettings.useDHCP              = 1;
    inout->OSsettings.useUDMA              = 1;
    inout->OSsettings.staticIP[0]          = 192;
    inout->OSsettings.staticIP[1]          = 168;
    inout->OSsettings.staticIP[2]          = 0;
    inout->OSsettings.staticIP[3]          = 250;
    inout->OSsettings.staticGateway[0]     = 192;
    inout->OSsettings.staticGateway[1]     = 168;
    inout->OSsettings.staticGateway[2]     = 0;
    inout->OSsettings.staticGateway[3]     = 1;
    inout->OSsettings.staticMask[0]        = 255;
    inout->OSsettings.staticMask[1]        = 255;
    inout->OSsettings.staticMask[2]        = 255;
    inout->OSsettings.staticMask[3]        = 0;
    inout->OSsettings.staticDNS1[0]        = 192;
    inout->OSsettings.staticDNS1[1]        = 168;
    inout->OSsettings.staticDNS1[2]        = 0;
    inout->OSsettings.staticDNS1[3]        = 1;
    inout->OSsettings.staticDNS2[0]        = 192;
    inout->OSsettings.staticDNS2[1]        = 168;
    inout->OSsettings.staticDNS2[2]        = 0;
    inout->OSsettings.staticDNS2[3]        = 1;


    inout->LCDsettings.enable5V            = 0;
    inout->LCDsettings.lcdType             = 0;
    inout->LCDsettings.nbLines             = HDD4780_DEFAULT_NBLINES;
    inout->LCDsettings.lineLength          = HDD4780_DEFAULT_LINELGTH;
    inout->LCDsettings.backlight           = 50;
    inout->LCDsettings.contrast            = 20;
    inout->LCDsettings.displayMsgBoot      = 0;
    inout->LCDsettings.customTextBoot      = 0;
    inout->LCDsettings.displayBIOSNameBoot = 0;

    for (uint8_t i = 0; i < (HDD4780_DEFAULT_LINELGTH + 1); i++) {
        inout->OSsettings.biosName512Bank[i]        = 0;
        inout->OSsettings.biosName256Bank[i]        = 0;
        inout->OSsettings.biosNameTSOPFullSplit0[i] = 0;
        inout->OSsettings.biosNameTSOPSplit1[i]     = 0;

        inout->LCDsettings.customString0[i]         = 0;
        inout->LCDsettings.customString1[i]         = 0;
        inout->LCDsettings.customString2[i]         = 0;
        inout->LCDsettings.customString3[i]         = 0;
    }

    inout->flashScript.scriptSize = 0;
}

static bool isBankOfThisModchip(uint8_t bank) {
    if (isXenium()) {
        return bank == BNKOS || bank == BNKFULLTSOP || (getXeniumBank(bank) != NULL && Xenium_isUsedByOS(bank) == false);
    }
    return getXeniumBank(bank) == NULL;
}

void validateSettings(_LPCmodSettings* settings) {
    if (isBankOfThisModchip(settings->OSsettings.activeBank) == false) {
        settings->OSsettings.activeBank = BNKOS;
    }
    if (isBankOfThisModchip(settings->OSsettings.altBank) == false) {
        settings->OSsettings.altBank = BNKOS;
    }
    if (settings->OSsettings.useUDMA > 1) { // 0xFF if saved by a version that didn't have this setting
        settings->OSsettings.useUDMA = 1;
    }
}

const char* LPCMod_LCDBankString(uint8_t bankID) {
    const char* name;

    switch (bankID) {
    case BNK512:
        name = LPCmodSettings.OSsettings.biosName512Bank;
        break;
    case BNK256:
        name = LPCmodSettings.OSsettings.biosName256Bank;
        break;
    case BNKTSOPSPLIT0:
    case BNKFULLTSOP:
        name   = LPCmodSettings.OSsettings.biosNameTSOPFullSplit0;
        bankID = LPCmodSettings.OSsettings.TSOPcontrol ? BNKTSOPSPLIT0 : BNKFULLTSOP;
        break;
    case BNKTSOPSPLIT1:
        name = LPCmodSettings.OSsettings.biosNameTSOPSplit1;
        break;
    default:
        return getXeniumBank(bankID) != NULL ? getXeniumBank(bankID)->name : "Menu";
    }

    return (name[0] != '\0') ? name : getSpecialSettingString(SpecialSettingsPtrArrayIndexName_ActiveBank, bankID);
}

const char* getSpecialSettingString(uint8_t SpecialSettingindex, uint8_t value) {
    switch (SpecialSettingindex) {
    case SpecialSettingsPtrArrayIndexName_ActiveBank:
    case SpecialSettingsPtrArrayIndexName_AltBank:
        switch (value) {
        case BNK512:
            return "512KB bank";
        case BNK256:
            return "256KB bank";
        case BNKTSOPSPLIT0:
            return "OnBoard Bank0";
        case BNKFULLTSOP:
            return "OnBoard BIOS";
        case BNKTSOPSPLIT1:
            return "OnBoard Bank1";
        case BNKOS:
            return "XBlast OS";
        }
        if (getXeniumBank(value) != NULL) {
            return getXeniumBank(value)->name;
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

// Without a modchip there is no saved fan speed, and the SMC can change the speed by itself at any time.
// Until the user picks one, use the current speed as the original value too, so it doesn't count as a change.
void followSMCFanSpeed(void) {
    uint8_t fanSpeed;

    if (isXBE() == false || isXBlastOnLPC()) {
        return; // The saved speed is used
    }
    if (LPCmodSettings.OSsettings.fanSpeed != LPCmodSettingsOrigFromFlash.OSsettings.fanSpeed) {
        return; // Set by the user
    }

    fanSpeed = I2CGetFanSpeed();
    if (fanSpeed < 10) {
        fanSpeed = 10;
    } else if (fanSpeed > 100) {
        fanSpeed = 100;
    }
    LPCmodSettings.OSsettings.fanSpeed              = fanSpeed;
    LPCmodSettingsOrigFromFlash.OSsettings.fanSpeed = fanSpeed;
}

bool emergencyRecoverSettings(void) {
    if (risefall_xpad_BUTTON(TRIGGER_XPAD_TRIGGER_RIGHT) &&
        risefall_xpad_BUTTON(TRIGGER_XPAD_TRIGGER_LEFT) &&
        risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_X) &&
        risefall_xpad_BUTTON(TRIGGER_XPAD_KEY_Y)) {
        populateSettingsStructWithDefault(&LPCmodSettings);

        return true;
    }

    return false;
}
