// SPDX-License-Identifier: GPL-2.0-or-later

#include "ModchipMenuActions.h"
#include "MenuActions.h"
#include "ResetMenuActions.h"
#include "TextMenu.h"
#include "lpcmod_v1.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/menu/misc/ConfirmDialog.h"
#include "xblast/menu/misc/OnScreenKeyboard.h"
#include "xblast/modchip/BootLCD.h"
#include "xblast/modchip/Xenium.h"
#include "xblast/settings/xblastSettings.h"

// Menu, every user bank, TSOP, and back to the menu. Skips the ones XBlast OS is in.
static uint8_t getNextXeniumBank(uint8_t bank, int direction) {
    const int count    = XENIUM_BANK_COUNT + 2;
    int       position = 0;

    if (bank == BNKFULLTSOP) {
        position = count - 1;
    }
    for (int i = 0; i < XENIUM_BANK_COUNT; i++) {
        if (xeniumBanks[i].bank == bank) {
            position = i + 1;
        }
    }

    do {
        position = (position + direction + count) % count;
    } while (position > 0 && position < count - 1 && Xenium_isUsedByOS(xeniumBanks[position - 1].bank));

    if (position == 0) {
        return BNKOS;
    }
    return position == count - 1 ? BNKFULLTSOP : xeniumBanks[position - 1].bank;
}

static uint8_t getNextBank(uint8_t bank, int direction) {
    static const uint32_t banks[]      = {BNKOS, BNK512, BNK256, BNKFULLTSOP};
    static const uint32_t splitBanks[] = {BNKOS, BNK512, BNK256, BNKTSOPSPLIT0, BNKTSOPSPLIT1}; // With TSOP control

    if (isXenium()) {
        return getNextXeniumBank(bank, direction);
    }
    if (LPCmodSettings.OSsettings.TSOPcontrol) {
        return getNextChoice(splitBanks, sizeof(splitBanks) / sizeof(splitBanks[0]), bank, direction);
    }
    return getNextChoice(banks, sizeof(banks) / sizeof(banks[0]), bank, direction);
}

static void changeActiveBank(char* text, int direction) {
    LPCmodSettings.OSsettings.activeBank = getNextBank(LPCmodSettings.OSsettings.activeBank, direction);
    strcpy(text, getSpecialSettingString(SpecialSettingsPtrArrayIndexName_ActiveBank, LPCmodSettings.OSsettings.activeBank));
}

void decrementActiveBank(void* itemStr) {
    changeActiveBank(itemStr, -1);
}

void incrementActiveBank(void* itemStr) {
    changeActiveBank(itemStr, 1);
}

static void changeAltBank(char* text, int direction) {
    LPCmodSettings.OSsettings.altBank = getNextBank(LPCmodSettings.OSsettings.altBank, direction);
    strcpy(text, getSpecialSettingString(SpecialSettingsPtrArrayIndexName_AltBank, LPCmodSettings.OSsettings.altBank));
}

void decrementAltBank(void* itemStr) {
    changeAltBank(itemStr, -1);
}

void incrementAltBank(void* itemStr) {
    changeAltBank(itemStr, 1);
}

void decrementbootTimeout(void* itemStr) {
    if (LPCmodSettings.OSsettings.bootTimeout > 0) {
        LPCmodSettings.OSsettings.bootTimeout -= 1;
    }
    sprintf(itemStr, "%ds", LPCmodSettings.OSsettings.bootTimeout);
}

void incrementbootTimeout(void* itemStr) {
    if (LPCmodSettings.OSsettings.bootTimeout < 240) { // I've got to set a limit there.
        LPCmodSettings.OSsettings.bootTimeout += 1;
    }
    sprintf(itemStr, "%ds", LPCmodSettings.OSsettings.bootTimeout);
}

void toggleQuickboot(void* itemStr) {
    (LPCmodSettings.OSsettings.Quickboot) = (LPCmodSettings.OSsettings.Quickboot) ? 0 : 1;
    setMenuToggleText(itemStr, LPCmodSettings.OSsettings.Quickboot);
}

void resetSettings(void* ignored) {
    if (ConfirmDialog("Confirm reset XBlast OS settings?")) {
        populateSettingsStructWithDefault(&LPCmodSettings);
        SlowReboot(NULL);
    }
}

void editBIOSName(void* bankID) {
    switch (*(uint8_t*)bankID) {
    case FlashBank_512Bank:
        OnScreenKeyboard(LPCmodSettings.OSsettings.biosName512Bank, BIOSNAMEMAXLENGTH, 3, FULL_KEYBOARD);
        break;
    case FlashBank_256Bank:
        OnScreenKeyboard(LPCmodSettings.OSsettings.biosName256Bank, BIOSNAMEMAXLENGTH, 3, FULL_KEYBOARD);
        break;
    case FlashBank_SplitTSOP0Bank:
    case FlashBank_FullTSOPBank:
        OnScreenKeyboard(LPCmodSettings.OSsettings.biosNameTSOPFullSplit0, BIOSNAMEMAXLENGTH, 3, FULL_KEYBOARD);
        break;
    case FlashBank_SplitTSOP1Bank:
        OnScreenKeyboard(LPCmodSettings.OSsettings.biosNameTSOPSplit1, BIOSNAMEMAXLENGTH, 3, FULL_KEYBOARD);
        break;
    }
    if (LPCmodSettings.LCDsettings.customTextBoot) {
        WriteLCDLine(3, JUSTIFYLEFT, LPCmodSettings.LCDsettings.customString3);
    }
}


void toggleTSOPcontrol(void* itemStr) {
    if (LPCmodSettings.OSsettings.TSOPcontrol) // If already active
    {
        LPCmodSettings.OSsettings.TSOPcontrol = 0x00; // turn OFF.
        if (LPCmodSettings.OSsettings.altBank == BNKTSOPSPLIT0 ||
            LPCmodSettings.OSsettings.altBank == BNKTSOPSPLIT1) // If altBank setting was set to TSOP bank 0 or 1.
        {
            LPCmodSettings.OSsettings.altBank = BNKFULLTSOP; // Single TSOP bank so make sure altBank is properly set.
        }
        if (LPCmodSettings.OSsettings.activeBank == BNKTSOPSPLIT0 ||
            LPCmodSettings.OSsettings.activeBank == BNKTSOPSPLIT1) // If activeBank setting was set to TSOP bank 0 or 1.
        {
            LPCmodSettings.OSsettings.activeBank = BNKFULLTSOP; // Single TSOP bank so make sure activeBank is properly set.
        }
    } else {
        LPCmodSettings.OSsettings.TSOPcontrol = 0x01;         // Make sure to toggle only bit1.
        if (LPCmodSettings.OSsettings.altBank == BNKFULLTSOP) // If altBank setting was set to TSOP FULL.
        {
            LPCmodSettings.OSsettings.altBank = BNKTSOPSPLIT0;
        }
        if (LPCmodSettings.OSsettings.activeBank == BNKFULLTSOP) // If activeBank setting was set to TSOP FULL.
        {
            LPCmodSettings.OSsettings.activeBank = BNKTSOPSPLIT0;
        }
    }

    setMenuToggleText(itemStr, LPCmodSettings.OSsettings.TSOPcontrol);
    breakOutOfMenu = 1; // TSOPMenuDynamic opens a new menu
}

void toggleTSOPhide(void* itemStr) {
    LPCmodSettings.OSsettings.TSOPhide = LPCmodSettings.OSsettings.TSOPhide ? 0 : 1;
    setMenuToggleText(itemStr, LPCmodSettings.OSsettings.TSOPhide);
}
