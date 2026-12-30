// SPDX-License-Identifier: GPL-2.0-or-later

#include "ModchipMenuActions.h"
#include "MenuActions.h"
#include "ModchipRegisters.h"
#include "ResetMenuActions.h"
#include "TextMenu.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/menu/misc/ConfirmDialog.h"
#include "xblast/menu/misc/OnScreenKeyboard.h"
#include "xblast/modchip/BootLCD.h"
#include "xblast/modchip/ModchipBanks.h"
#include "xblast/settings/xblastSettings.h"

// Menu, every user bank, TSOP, and back to the menu. Skips the ones XBlast OS is in.
static uint8_t getNextUserBank(uint8_t bank, int direction) {
    const int count    = getUserBankCount() + 2;
    int       position = 0;

    if (bank == BNKFULLTSOP) {
        position = count - 1;
    }
    for (int i = 0; i < getUserBankCount(); i++) {
        if (getUserBank(i)->bank == bank) {
            position = i + 1;
        }
    }

    do {
        position = (position + direction + count) % count;
    } while (position > 0 && position < count - 1 && isUsedByOS(getUserBank(position - 1)->bank));

    if (position == 0) {
        return BNKOS;
    }
    return position == count - 1 ? BNKFULLTSOP : getUserBank(position - 1)->bank;
}

static uint8_t getNextBank(uint8_t bank, int direction) {
    static const uint32_t banks[]      = {BNKOS, BNK512, BNK256, BNKFULLTSOP};
    static const uint32_t splitBanks[] = {BNKOS, BNK512, BNK256, BNKTSOPSPLIT0, BNKTSOPSPLIT1}; // With TSOP control

    if (hasUserBanks()) {
        return getNextUserBank(bank, direction);
    }
    if (xblastSettings.OSsettings.TSOPcontrol) {
        return getNextChoice(splitBanks, sizeof(splitBanks) / sizeof(splitBanks[0]), bank, direction);
    }
    return getNextChoice(banks, sizeof(banks) / sizeof(banks[0]), bank, direction);
}

static void changeActiveBank(char* text, int direction) {
    xblastSettings.OSsettings.activeBank = getNextBank(xblastSettings.OSsettings.activeBank, direction);
    strcpy(text, getBankName(xblastSettings.OSsettings.activeBank));
}

void decrementActiveBank(void* itemStr) {
    changeActiveBank(itemStr, -1);
}

void incrementActiveBank(void* itemStr) {
    changeActiveBank(itemStr, 1);
}

static void changeAltBank(char* text, int direction) {
    xblastSettings.OSsettings.altBank = getNextBank(xblastSettings.OSsettings.altBank, direction);
    strcpy(text, getBankName(xblastSettings.OSsettings.altBank));
}

void decrementAltBank(void* itemStr) {
    changeAltBank(itemStr, -1);
}

void incrementAltBank(void* itemStr) {
    changeAltBank(itemStr, 1);
}

void decrementbootTimeout(void* itemStr) {
    if (xblastSettings.OSsettings.bootTimeout > 0) {
        xblastSettings.OSsettings.bootTimeout -= 1;
    }
    sprintf(itemStr, "%ds", xblastSettings.OSsettings.bootTimeout);
}

void incrementbootTimeout(void* itemStr) {
    if (xblastSettings.OSsettings.bootTimeout < 240) { // I've got to set a limit there.
        xblastSettings.OSsettings.bootTimeout += 1;
    }
    sprintf(itemStr, "%ds", xblastSettings.OSsettings.bootTimeout);
}

void toggleQuickboot(void* itemStr) {
    (xblastSettings.OSsettings.Quickboot) = (xblastSettings.OSsettings.Quickboot) ? 0 : 1;
    setMenuToggleText(itemStr, xblastSettings.OSsettings.Quickboot);
}

void resetSettings(void* ignored) {
    if (ConfirmDialog("Confirm reset XBlast OS settings?")) {
        populateSettingsStructWithDefault(&xblastSettings);
        SlowReboot(NULL);
    }
}

void editBIOSName(void* bankID) {
    switch (*(uint8_t*)bankID) {
    case FlashBank_512Bank:
        OnScreenKeyboard(xblastSettings.OSsettings.biosName512Bank, BIOSNAMEMAXLENGTH, 3, FULL_KEYBOARD);
        break;
    case FlashBank_256Bank:
        OnScreenKeyboard(xblastSettings.OSsettings.biosName256Bank, BIOSNAMEMAXLENGTH, 3, FULL_KEYBOARD);
        break;
    case FlashBank_SplitTSOP0Bank:
    case FlashBank_FullTSOPBank:
        OnScreenKeyboard(xblastSettings.OSsettings.biosNameTSOPFullSplit0, BIOSNAMEMAXLENGTH, 3, FULL_KEYBOARD);
        break;
    case FlashBank_SplitTSOP1Bank:
        OnScreenKeyboard(xblastSettings.OSsettings.biosNameTSOPSplit1, BIOSNAMEMAXLENGTH, 3, FULL_KEYBOARD);
        break;
    }
    if (xblastSettings.LCDsettings.customTextBoot) {
        WriteLCDLine(3, JUSTIFYLEFT, xblastSettings.LCDsettings.customString3);
    }
}


void toggleTSOPcontrol(void* itemStr) {
    if (xblastSettings.OSsettings.TSOPcontrol) // If already active
    {
        xblastSettings.OSsettings.TSOPcontrol = 0x00; // turn OFF.
        if (xblastSettings.OSsettings.altBank == BNKTSOPSPLIT0 ||
            xblastSettings.OSsettings.altBank == BNKTSOPSPLIT1) // If altBank setting was set to TSOP bank 0 or 1.
        {
            xblastSettings.OSsettings.altBank = BNKFULLTSOP; // Single TSOP bank so make sure altBank is properly set.
        }
        if (xblastSettings.OSsettings.activeBank == BNKTSOPSPLIT0 ||
            xblastSettings.OSsettings.activeBank == BNKTSOPSPLIT1) // If activeBank setting was set to TSOP bank 0 or 1.
        {
            xblastSettings.OSsettings.activeBank = BNKFULLTSOP; // Single TSOP bank so make sure activeBank is properly set.
        }
    } else {
        xblastSettings.OSsettings.TSOPcontrol = 0x01;         // Make sure to toggle only bit1.
        if (xblastSettings.OSsettings.altBank == BNKFULLTSOP) // If altBank setting was set to TSOP FULL.
        {
            xblastSettings.OSsettings.altBank = BNKTSOPSPLIT0;
        }
        if (xblastSettings.OSsettings.activeBank == BNKFULLTSOP) // If activeBank setting was set to TSOP FULL.
        {
            xblastSettings.OSsettings.activeBank = BNKTSOPSPLIT0;
        }
    }

    setMenuToggleText(itemStr, xblastSettings.OSsettings.TSOPcontrol);
    breakOutOfMenu = 1; // TSOPMenuDynamic opens a new menu
}

void toggleTSOPhide(void* itemStr) {
    xblastSettings.OSsettings.TSOPhide = xblastSettings.OSsettings.TSOPhide ? 0 : 1;
    setMenuToggleText(itemStr, xblastSettings.OSsettings.TSOPhide);
}
