// SPDX-License-Identifier: GPL-2.0-or-later

#include "BootIde.h"
#include "FlashDriver.h"
#include "FlashMenuActions.h"
#include "MenuInits.h"
#include "WebServerOps.h"
#include "lpcmod_v1.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/modchip/BootLPCMod.h"
#include "xblast/modchip/ModchipBanks.h"
#include "xblast/modchip/Xenium.h"


// In the menu, with the bank to flash or dump
static void addXeniumBank(TEXTMENU* menuPtr, FlashBank bank, bool isInUse) {
    char name[MENUCAPTIONSIZE];

    if (isInUse) {
        sprintf(name, "%s, in use", Xenium_getBankName(bank));
        addMenuItemWithValue(menuPtr, name, BankSelectDynamic, FlashBank_OSBank);
    } else if (Xenium_isUsedByOS(bank) == false) { // Doesn't share a part of ours
        addMenuItemWithValue(menuPtr, Xenium_getBankName(bank), BankSelectDynamic, bank);
    }
}

TEXTMENU* BankSelectMenuInit(void) {
    TEXTMENU* menuPtr = newTextMenu("Select flash bank");

    if (isXenium()) {
        const bool isInMain     = Xenium_isUsedByOS(FlashBank_XeniumMain);
        const bool isInRecovery = Xenium_isUsedByOS(FlashBank_XeniumRecovery);

        for (int i = 0; i < XENIUM_BANK_COUNT; i++) {
            addXeniumBank(menuPtr, xeniumBanks[i].bank, Xenium_getUserBank() == &xeniumBanks[i]);
        }
        if (isXBE() == false && Xenium_getUserBank() == NULL && isInMain == false && isInRecovery == false) { // The one of XeniumOS
            addXeniumBank(menuPtr, FlashBank_OSBank, true);
        }
        addXeniumBank(menuPtr, FlashBank_XeniumMain, isInMain);
        addXeniumBank(menuPtr, FlashBank_XeniumRecovery, isInRecovery);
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
    } else if (isXenium()) {
        if (target == FlashBank_OSBank && isXBE() == false) {
            sprintf(menuPtr->caption, "Flash menu : %s, in use", Xenium_getBankName(target));
        } else if ((getXeniumBank(target) != NULL || Xenium_isSystemBank(target)) && Xenium_isUsedByOS(target) == false) {
            sprintf(menuPtr->caption, "Flash menu : %s", Xenium_getBankName(target));
        } else {
            strcpy(menuPtr->caption, "UNKNOWN BANK. GO BACK!");
            target = FlashBank_NoBank;
        }

        selectFlashBank(target);
    } else if (isXBlastOnTSOP()) {
        if (LPCmodSettings.OSsettings.TSOPcontrol) {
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
