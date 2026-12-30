// SPDX-License-Identifier: GPL-2.0-or-later

#include "BootIde.h"
#include "FlashDriver.h"
#include "FlashMenuActions.h"
#include "MenuInits.h"
#include "ModchipRegisters.h"
#include "WebServerOps.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/modchip/ModchipBanks.h"
#include "xblast/modchip/ModchipControl.h"


// In the menu, with the bank to flash or dump
static void addBank(TEXTMENU* menuPtr, FlashBank bank, bool isInUse) {
    char name[MENUCAPTIONSIZE];

    if (isInUse) {
        sprintf(name, "%s, in use", getModchipBankName(bank));
        addMenuItemWithValue(menuPtr, name, BankSelectDynamic, FlashBank_OSBank);
    } else if (isUsedByOS(bank) == false) { // Doesn't share a part of ours
        addMenuItemWithValue(menuPtr, getModchipBankName(bank), BankSelectDynamic, bank);
    }
}

TEXTMENU* BankSelectMenuInit(void) {
    TEXTMENU* menuPtr = newTextMenu("");

    // The full name of the Pre-Edition doesn't fit
    sprintf(menuPtr->caption, "Select %s flash bank", isPreEdition() ? "XBlast Lite V1" : getModchipName());

    if (hasUserBanks()) {
        const FlashBank mainBank     = isModxo() ? FlashBank_ModxoMain : FlashBank_XeniumMain;
        const bool      isInMain     = isUsedByOS(mainBank);
        const bool      isInRecovery = isUsedByOS(FlashBank_XeniumRecovery);

        for (int i = 0; i < getUserBankCount(); i++) {
            addBank(menuPtr, getUserBank(i)->bank, getStartUserBank() == getUserBank(i));
        }
        if (isXBE() == false && getStartUserBank() == NULL && isInMain == false && isInRecovery == false) { // The one of XeniumOS
            addBank(menuPtr, FlashBank_OSBank, true);
        }
        addBank(menuPtr, mainBank, isInMain);
        if (isXenium()) {
            addBank(menuPtr, FlashBank_XeniumRecovery, isInRecovery);
        }
        return menuPtr;
    }

    addMenuItemWithValue(menuPtr, "Bank0 (512KB)", BankSelectDynamic, FlashBank_512Bank);
    addMenuItemWithValue(menuPtr, "Bank1 (256KB)", BankSelectDynamic, FlashBank_256Bank);
    addMenuItemWithValue(menuPtr, "Bank2 (OS)", BankSelectDynamic, FlashBank_OSBank);

    return menuPtr;
}

void TSOPBankSelectMenuDynamic(void* bank) {
    TEXTMENU* menuPtr = newTextMenu("Select TSOP flash bank");

    addMenuItemWithValue(menuPtr, "TSOP bank0", BankSelectDynamic, FlashBank_SplitTSOP0Bank);
    addMenuItemWithValue(menuPtr, "TSOP bank1", BankSelectDynamic, FlashBank_SplitTSOP1Bank);

    ResetDrawChildTextMenu(menuPtr);
}

void BankSelectDynamic(void* bank) {
    FlashBank target  = *(FlashBank*)bank;
    TEXTMENU* menuPtr = newTextMenu("");

    if (TSOPRecoveryMode) {
        if (target == FlashBank_FullTSOPBank) {
            strcpy(menuPtr->caption, "Flash menu : Full TSOP recover");
        } else if (target == FlashBank_SplitTSOP0Bank) {
            strcpy(menuPtr->caption, "Flash menu : bank0 TSOP recover");
        } else if (target == FlashBank_SplitTSOP1Bank) {
            strcpy(menuPtr->caption, "Flash menu : bank1 TSOP recover");
        } else {
            strcpy(menuPtr->caption, "UNKNOWN BANK. GO BACK!");
            target = FlashBank_NoBank;
        }

        selectFlashBank(target);

    } else if (isXBlastOnLPC()) {
        if (target == FlashBank_OSBank) {
            strcpy(menuPtr->caption, "Flash menu : OS bank");
        } else if (target == FlashBank_256Bank) {
            strcpy(menuPtr->caption, "Flash menu : 256KB bank");
        } else if (target == FlashBank_512Bank) {
            strcpy(menuPtr->caption, "Flash menu : 512KB bank");
        } else {
            strcpy(menuPtr->caption, "UNKNOWN BANK. GO BACK!");
            target = FlashBank_NoBank;
        }

        selectFlashBank(target);
    } else if (hasUserBanks()) {
        if (target == FlashBank_OSBank && isXBE() == false) {
            sprintf(menuPtr->caption, "Flash menu : %s, in use", getModchipBankName(target));
        } else if ((findUserBank(target) != NULL || isSystemBank(target)) && isUsedByOS(target) == false) {
            sprintf(menuPtr->caption, "Flash menu : %s", getModchipBankName(target));
        } else {
            strcpy(menuPtr->caption, "UNKNOWN BANK. GO BACK!");
            target = FlashBank_NoBank;
        }

        selectFlashBank(target);
    } else if (isXBlastOnTSOP()) {
        if (xblastSettings.OSsettings.TSOPcontrol) {
            if (target == FlashBank_SplitTSOP0Bank) {
                strcpy(menuPtr->caption, "Flash menu : TSOP bank0");
            } else if (target == FlashBank_SplitTSOP1Bank) {
                strcpy(menuPtr->caption, "Flash menu : TSOP bank1");
            } else {
                strcpy(menuPtr->caption, "UNKNOWN BANK. GO BACK!");
                target = FlashBank_NoBank;
            }

            selectFlashBank(target);
        } else {
            strcpy(menuPtr->caption, "Flash menu : TSOP");
            target = FlashBank_FullTSOPBank;
            selectFlashBank(target);
        }
    } else {
        strcpy(menuPtr->caption, "Flash menu : Unknown device");
        target = FlashBank_NoBank;
    }

    addMenuItem(menuPtr, "HDD/USB", flashFromHDD, NULL);
    addMenuItemWithValue(menuPtr, "Network", enableNetflash, WebServerOps_BIOSFlash);
    for (int i = 0; i < 2; ++i) {
        if (driveInfo[i].exists && driveInfo[i].isAtapi) {
            addMenuItemWithValue(menuPtr, "CD", flashFromCD, i);
        }
    }
    // The other way around: flash to file.
    addMenuItemWithValue(menuPtr, "Dump BIOS to HDD/USB", dumpBank, target);
    if (canEraseBank(target)) {
        addMenuItemWithValue(menuPtr, "Erase bank", eraseBank, target);
    }

    ResetDrawChildTextMenu(menuPtr);
}
