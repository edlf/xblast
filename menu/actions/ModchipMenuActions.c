/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "ModchipMenuActions.h"
#include "IconMenu.h"
#include "LEDMenuActions.h"
#include "ResetMenuActions.h"
#include "TextMenu.h"
#include "boot.h"
#include "lib/LPCMod/BootLCD.h"
#include "lib/LPCMod/Xenium.h"
#include "lpcmod_v1.h"
#include "menu/misc/ConfirmDialog.h"
#include "menu/misc/OnScreenKeyboard.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/settings/xblastSettings.h"

static void          interlinkMenuItems(TEXTMENUITEM *first, TEXTMENUITEM *second);

// Menu, every user bank, TSOP, and back to the menu. Skips the ones XBlast OS is in.
static unsigned char getNextXeniumBank(unsigned char bank, int direction) {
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

static unsigned char getPreviousBank(unsigned char bank) {
    if (isXenium()) {
        return getNextXeniumBank(bank, -1);
    }

    switch (bank) {
    case BNKOS:
        return LPCmodSettings.OSsettings.TSOPcontrol ? BNKTSOPSPLIT1 : BNKFULLTSOP;
    case BNK512:
        return BNKOS;
    case BNK256:
        return BNK512;
    case BNKTSOPSPLIT0:
    case BNKFULLTSOP:
        return BNK256;
    case BNKTSOPSPLIT1:
        return BNKTSOPSPLIT0;
    default:
        return bank;
    }
}

static unsigned char getNextBank(unsigned char bank) {
    if (isXenium()) {
        return getNextXeniumBank(bank, 1);
    }

    switch (bank) {
    case BNKOS:
        return BNK512;
    case BNK512:
        return BNK256;
    case BNK256:
        return LPCmodSettings.OSsettings.TSOPcontrol ? BNKTSOPSPLIT0 : BNKFULLTSOP;
    case BNKTSOPSPLIT0:
        return BNKTSOPSPLIT1;
    case BNKTSOPSPLIT1:
    case BNKFULLTSOP:
        return BNKOS;
    default:
        return bank;
    }
}

void decrementActiveBank(void *itemStr) {
    LPCmodSettings.OSsettings.activeBank = getPreviousBank(LPCmodSettings.OSsettings.activeBank);
    strcpy(itemStr, getSpecialSettingString(SpecialSettingsPtrArrayIndexName_ActiveBank, LPCmodSettings.OSsettings.activeBank));
}

void incrementActiveBank(void *itemStr) {
    LPCmodSettings.OSsettings.activeBank = getNextBank(LPCmodSettings.OSsettings.activeBank);
    strcpy(itemStr, getSpecialSettingString(SpecialSettingsPtrArrayIndexName_ActiveBank, LPCmodSettings.OSsettings.activeBank));
}

void incrementAltBank(void *itemStr) {
    LPCmodSettings.OSsettings.altBank = getNextBank(LPCmodSettings.OSsettings.altBank);
    strcpy(itemStr, getSpecialSettingString(SpecialSettingsPtrArrayIndexName_AltBank, LPCmodSettings.OSsettings.altBank));
}

void decrementbootTimeout(void *itemStr) {
    if (LPCmodSettings.OSsettings.bootTimeout > 0) // Logic
    {
        LPCmodSettings.OSsettings.bootTimeout -= 1;
    }

    sprintf(itemStr, "%ds", LPCmodSettings.OSsettings.bootTimeout);
    return;
}
void incrementbootTimeout(void *itemStr) {
    if (LPCmodSettings.OSsettings.bootTimeout < 240) // I've got to set a limit there.
    {
        LPCmodSettings.OSsettings.bootTimeout += 1;
    }
    sprintf(itemStr, "%ds", LPCmodSettings.OSsettings.bootTimeout);
    return;
}

void toggleQuickboot(void *itemStr) {
    (LPCmodSettings.OSsettings.Quickboot) = (LPCmodSettings.OSsettings.Quickboot) ? 0 : 1;
    setMenuToggleText(itemStr, LPCmodSettings.OSsettings.Quickboot);
}

void resetSettings(void *ignored) {
    if (ConfirmDialog("Confirm reset XBlast OS settings?", 1)) {
        return;
    }
    populateSettingsStructWithDefault(&LPCmodSettings);
    SlowReboot(NULL);
}

void editBIOSName(void *bankID) {
    switch (*(unsigned char *)bankID) {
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
        xLCD.PrintLine(3, JUSTIFYLEFT, LPCmodSettings.LCDsettings.customString3);
    }
}


// The function below requires that the menu items be in that order:
// Quickboot bank->Alternative Bank->TSOP Control
void toggleTSOPcontrol(void *customStruct) {
    BankSelectCommonParams *params = (BankSelectCommonParams *)customStruct;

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

    reorderTSOPNameMenuEntries(params);
    strcpy(params->powerButString, getSpecialSettingString(SpecialSettingsPtrArrayIndexName_ActiveBank, LPCmodSettings.OSsettings.activeBank));
    strcpy(params->ejectButString, getSpecialSettingString(SpecialSettingsPtrArrayIndexName_AltBank, LPCmodSettings.OSsettings.altBank));
    setMenuToggleText(params->tsopControlString, LPCmodSettings.OSsettings.TSOPcontrol);
}

void toggleTSOPhide(void *itemStr) {
    LPCmodSettings.OSsettings.TSOPhide = LPCmodSettings.OSsettings.TSOPhide ? 0 : 1;
    setMenuToggleText(itemStr, LPCmodSettings.OSsettings.TSOPhide);
}

void reorderTSOPNameMenuEntries(BankSelectCommonParams *params) {
    if (LPCmodSettings.OSsettings.TSOPcontrol) {
        interlinkMenuItems(params->bank256ItemPtr, params->tsopBank0ItemPtr);
        interlinkMenuItems(params->tsopBank0ItemPtr, params->tsopBank1ItemPtr);
        interlinkMenuItems(params->tsopBank1ItemPtr, params->resetAllItemPtr);
    } else {
        interlinkMenuItems(params->bank256ItemPtr, params->tsopFullItemPtr);
        interlinkMenuItems(params->tsopFullItemPtr, params->resetAllItemPtr);
    }
}

static void interlinkMenuItems(TEXTMENUITEM *first, TEXTMENUITEM *second) {
    first->nextMenuItem      = second;
    second->previousMenuItem = first;
}
