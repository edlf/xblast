// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * xblastSettings.c
 *
 *  Created on: Aug 11, 2016
 *      Author: cromwelldev
 */

#include "xblastSettings.h"
#include "LEDMenuActions.h"
#include "ModchipRegisters.h"
#include "config.h"
#include "drivers/usb/sys/xpad.h"
#include "i2c.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/menu/Theme.h"
#include "xblast/modchip/ModchipBanks.h"
#include "xblast/modchip/UserBanks.h"

#include "xblastSettingsDefs.h"

#define DEFAULT_FANSPEED 20

static void setIPAddress(uint8_t address[4], uint8_t first, uint8_t second, uint8_t third, uint8_t fourth) {
    address[0] = first;
    address[1] = second;
    address[2] = third;
    address[3] = fourth;
}

// What isn't set here, like the backup of the EEPROM, is the same as in erased flash.
void populateSettingsStructWithDefault(XBlastSettings* settings) {
    _OSsettings_V1*  os  = &settings->OSsettings;
    _LCDsettings_V1* lcd = &settings->LCDsettings;

    memset(settings, 0xFF, sizeof(XBlastSettings));
    settings->settingsVersion        = CurrentSettingsVersionNumber;
    settings->flashScript.scriptSize = 0;

    os->activeBank                   = getDefaultBootBank();
    os->altBank                      = BNKOS;
    os->Quickboot                    = 0;
    os->selectedMenuItem             = BNK512;
    os->fanSpeed                     = DEFAULT_FANSPEED;
    os->bootTimeout                  = BOOT_TIMEWAIT;
    os->LEDColor                     = LED_ORANGE; // Looks yellow on the Xbox
    os->TSOPcontrol                  = 0;
    os->TSOPhide                     = 0;
    os->runBankScript                = 0;
    os->runBootScript                = 0;
#ifdef DEFAULT_ENABLE_VGA
    os->enableVGA = 1;
#else
    os->enableVGA = 0;
#endif
    os->theme           = 0;
    os->enableNetwork   = 1;
    os->useDHCP         = 1;
    os->useUDMA         = 1;
    os->screenSaver     = 1;
    os->checkIPConflict = 0;
    os->modchip         = ModchipChoice_Auto;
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
    lcd->i2cAddress          = DEFAULT_LCD_ADDRESS;
    lcd->displayMsgBoot      = 0;
    lcd->customTextBoot      = 0;
    lcd->displayBIOSNameBoot = 0;

    for (int i = 0; i < SETTING_COUNT; i++) {
        if (settingInfos[i].kind == SettingKind_Text) {
            memset(getSetting(settings, i), 0, SETTING_TEXT_SIZE);
        }
    }
}

void validateSettings(XBlastSettings* settings) {
    if (isBankOfThisModchip(settings->OSsettings.activeBank) == false) {
        settings->OSsettings.activeBank = BNKOS;
    }
    if (isBankOfThisModchip(settings->OSsettings.altBank) == false) {
        settings->OSsettings.altBank = BNKOS;
    }
    if (settings->OSsettings.useUDMA > 1) { // 0xFF if saved by a version that didn't have this setting
        settings->OSsettings.useUDMA = 1;
    }
    if (settings->OSsettings.screenSaver > 1) { // Same here
        settings->OSsettings.screenSaver = 1;
    }
    if (settings->OSsettings.checkIPConflict > 1) {
        settings->OSsettings.checkIPConflict = 0;
    }
    if (settings->OSsettings.modchip >= ModchipChoice_COUNT) {
        settings->OSsettings.modchip = ModchipChoice_Auto;
    }
    if (settings->OSsettings.theme >= THEME_COUNT) {
        settings->OSsettings.theme = 0;
    }
    if (isLCDAddress(settings->LCDsettings.i2cAddress) == false) { // Same as for UDMA
        settings->LCDsettings.i2cAddress = DEFAULT_LCD_ADDRESS;
    }
}

const char* getLCDBankName(uint8_t bankID) {
    const char* name;

    switch (bankID) {
    case BNK512:
        name = xblastSettings.OSsettings.biosName512Bank;
        break;
    case BNK256:
        name = xblastSettings.OSsettings.biosName256Bank;
        break;
    case BNKTSOPSPLIT0:
    case BNKFULLTSOP:
        name   = xblastSettings.OSsettings.biosNameTSOPFullSplit0;
        bankID = xblastSettings.OSsettings.TSOPcontrol ? BNKTSOPSPLIT0 : BNKFULLTSOP;
        break;
    case BNKTSOPSPLIT1:
        name = xblastSettings.OSsettings.biosNameTSOPSplit1;
        break;
    default:
        if (findUserBank(bankID) == NULL) {
            return "Menu";
        }
        return UserBanks_getName(bankID) != NULL ? UserBanks_getName(bankID) : getBankName(bankID);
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
        return findUserBank(bank) != NULL ? findUserBank(bank)->name : NULL;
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
    case LCDTYPE_US2066:
        return "US2066";
    default:
        return NULL;
    }
}

// The ones of the PCF8574 and the PCF8574A. The displays that don't need these are at 0x3C or 0x3D.
bool isLCDAddress(uint8_t address) {
    return (address >= 0x20 && address <= 0x27) || (address >= 0x38 && address <= 0x3F);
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
    if (xblastSettings.OSsettings.fanSpeed != savedSettings.OSsettings.fanSpeed) {
        return; // Set by the user
    }

    fanSpeed                           = limitFanSpeed(smcGetFanSpeed());
    xblastSettings.OSsettings.fanSpeed = fanSpeed;
    savedSettings.OSsettings.fanSpeed  = fanSpeed;
}

bool emergencyRecoverSettings(void) {
    if (isRightTriggerHeld() &&
        isLeftTriggerHeld() &&
        isXPressed() &&
        isYPressed()) {
        populateSettingsStructWithDefault(&xblastSettings);

        return true;
    }

    return false;
}
