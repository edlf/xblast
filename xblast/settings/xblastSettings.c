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

static void setIPAddress(uint8_t address[4], uint8_t first, uint8_t second, uint8_t third, uint8_t fourth) {
    address[0] = first;
    address[1] = second;
    address[2] = third;
    address[3] = fourth;
}

static uint8_t getDefaultBank(void) {
    if (isXBlastCompatible()) {
        return BNK512;
    }
    if (isXenium()) {
        return BNKOS; // Until the user picks one, there is no way to tell which banks have a BIOS
    }
    return NOBNKID;
}

// What isn't set here, like the backup of the EEPROM, is the same as in erased flash.
void populateSettingsStructWithDefault(_LPCmodSettings* settings) {
    _OSsettings_V1*  os  = &settings->OSsettings;
    _LCDsettings_V1* lcd = &settings->LCDsettings;

    memset(settings, 0xFF, sizeof(_LPCmodSettings));
    settings->settingsVersion        = CurrentSettingsVersionNumber;
    settings->flashScript.scriptSize = 0;

    os->activeBank                   = getDefaultBank();
    os->altBank                      = BNKOS;
    os->Quickboot                    = 0;
    os->selectedMenuItem             = BNK512;
    os->fanSpeed                     = DEFAULT_FANSPEED;
    os->bootTimeout                  = BOOT_TIMEWAIT;
    os->LEDColor                     = LED_GREEN; // Set for next boot
    os->TSOPcontrol                  = 0;
    os->TSOPhide                     = 0;
    os->runBankScript                = 0;
    os->runBootScript                = 0;
#ifdef DEFAULT_ENABLE_VGA
    os->enableVGA = 1;
#else
    os->enableVGA = 0;
#endif
    os->backgroundColorPreset = isPreEdition() ? 1 : 0; // Purple or blue
    os->enableNetwork         = 1;
    os->useDHCP               = 1;
    os->useUDMA               = 1;
    setIPAddress(os->staticIP, 192, 168, 0, 250);
    setIPAddress(os->staticGateway, 192, 168, 0, 1);
    setIPAddress(os->staticMask, 255, 255, 255, 0);
    setIPAddress(os->staticDNS1, 192, 168, 0, 1);
    setIPAddress(os->staticDNS2, 192, 168, 0, 1);

    lcd->enable5V            = 0;
    lcd->lcdType             = LCDTYPE_HD44780;
    lcd->nbLines             = HDD4780_DEFAULT_NBLINES;
    lcd->lineLength          = HDD4780_DEFAULT_LINELGTH;
    lcd->backlight           = 50;
    lcd->contrast            = 20;
    lcd->displayMsgBoot      = 0;
    lcd->customTextBoot      = 0;
    lcd->displayBIOSNameBoot = 0;

    for (int i = 0; i < SETTING_COUNT; i++) {
        if (settingInfos[i].kind == SettingKind_Text) {
            memset(getSetting(settings, i), 0, SETTING_TEXT_SIZE);
        }
    }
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
    if (settings->OSsettings.backgroundColorPreset > 1) {
        settings->OSsettings.backgroundColorPreset = 0; // Blue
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

    return (name[0] != '\0') ? name : getBankName(bankID);
}

const char* getBankName(uint8_t bank) {
    switch (bank) {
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
    default:
        return getXeniumBank(bank) != NULL ? getXeniumBank(bank)->name : NULL;
    }
}

const char* getLEDColorName(uint8_t color) {
    switch (color) {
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
    default:
        return NULL;
    }
}

const char* getLCDTypeName(uint8_t type) {
    switch (type) {
    case LCDTYPE_HD44780:
        return "HD44780";
    case LCDTYPE_KS0073:
        return "KS0073";
    default:
        return NULL;
    }
}

uint8_t limitFanSpeed(uint8_t speed) {
    if (speed < MIN_FAN_SPEED) {
        return MIN_FAN_SPEED;
    }
    if (speed > MAX_FAN_SPEED) {
        return MAX_FAN_SPEED;
    }
    return speed;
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

    fanSpeed                                        = limitFanSpeed(I2CGetFanSpeed());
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
