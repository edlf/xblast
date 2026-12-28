/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************
 */

#include "BootIde.h"
#include "FlashDriver.h"
#include "FlashMenuActions.h"
#include "MenuInits.h"
#include "WebServerOps.h"
#include "config.h"
#include "lpcmod_v1.h"
#include "string.h"
#include "xblast/HardwareIdentifier.h"
#include "xblast/modchip/BootLPCMod.h"
#include "xblast/modchip/Xenium.h"


TEXTMENU *BankSelectMenuInit(void) {
    TEXTMENU *menuPtr = newTextMenu("Select flash bank");

    if (isXenium()) {
        for (int i = 0; i < XENIUM_BANK_COUNT; i++) {
            if (Xenium_isUsedByOS(xeniumBanks[i].bank) == false) {
                addMenuItemWithValue(menuPtr, xeniumBanks[i].name, BankSelectDynamic, xeniumBanks[i].bank);
            }
        }
        if (isXBE() == false) {
            addMenuItemWithValue(menuPtr, "XBlast OS bank", BankSelectDynamic, FlashBank_OSBank);
        }
        return menuPtr;
    }

    addMenuItemWithValue(menuPtr, "Bank0 (512KB)", BankSelectDynamic, FlashBank_512Bank);
    addMenuItemWithValue(menuPtr, "Bank1 (256KB)", BankSelectDynamic, FlashBank_256Bank);
    addMenuItemWithValue(menuPtr, "Bank2 (OS)", BankSelectDynamic, FlashBank_OSBank);

    return menuPtr;
}

void TSOPBankSelectMenuDynamic(void *bank) {
    TEXTMENU *menuPtr = newTextMenu("Select TSOP flash bank");

    addMenuItemWithValue(menuPtr, "TSOP bank0", BankSelectDynamic, FlashBank_SplitTSOP0Bank);
    addMenuItemWithValue(menuPtr, "TSOP bank1", BankSelectDynamic, FlashBank_SplitTSOP1Bank);

    ResetDrawChildTextMenu(menuPtr);
}

void BankSelectDynamic(void *bank) {
    FlashBank target  = *(FlashBank *)bank;
    TEXTMENU *menuPtr = newTextMenu("");

    if (TSOPRecoveryMode) {
        if (target == FlashBank_FullTSOPBank) {
            strcpy(menuPtr->szCaption, "Flash menu : Full TSOP recover");
        } else if (target == FlashBank_SplitTSOP0Bank) {
            strcpy(menuPtr->szCaption, "Flash menu : bank0 TSOP recover");
        } else if (target == FlashBank_SplitTSOP1Bank) {
            strcpy(menuPtr->szCaption, "Flash menu : bank1 TSOP recover");
        } else {
            strcpy(menuPtr->szCaption, "UNKNOWN BANK. GO BACK!");
            target = FlashBank_NoBank;
        }

        selectFlashBank(target);

    } else if (isXBlastOnLPC()) {
        if (target == FlashBank_OSBank) {
            strcpy(menuPtr->szCaption, "Flash menu : OS bank");
        } else if (target == FlashBank_256Bank) {
            strcpy(menuPtr->szCaption, "Flash menu : 256KB bank");
        } else if (target == FlashBank_512Bank) {
            strcpy(menuPtr->szCaption, "Flash menu : 512KB bank");
        } else {
            strcpy(menuPtr->szCaption, "UNKNOWN BANK. GO BACK!");
            target = FlashBank_NoBank;
        }

        selectFlashBank(target);
    } else if (isXenium()) {
        if (target == FlashBank_OSBank && isXBE() == false) {
            strcpy(menuPtr->szCaption, "Flash menu : OS bank");
        } else if (getXeniumBank(target) != NULL && Xenium_isUsedByOS(target) == false) {
            sprintf(menuPtr->szCaption, "Flash menu : %s", getXeniumBank(target)->name);
        } else {
            strcpy(menuPtr->szCaption, "UNKNOWN BANK. GO BACK!");
            target = FlashBank_NoBank;
        }

        selectFlashBank(target);
    } else if (isXBlastOnTSOP()) {
        if (LPCmodSettings.OSsettings.TSOPcontrol) {
            if (target == FlashBank_SplitTSOP0Bank) {
                strcpy(menuPtr->szCaption, "Flash menu : TSOP bank0");
            } else if (target == FlashBank_SplitTSOP1Bank) {
                strcpy(menuPtr->szCaption, "Flash menu : TSOP bank1");
            } else {
                strcpy(menuPtr->szCaption, "UNKNOWN BANK. GO BACK!");
                target = FlashBank_NoBank;
            }

            selectFlashBank(target);
        } else {
            strcpy(menuPtr->szCaption, "Flash menu : TSOP");
            target = FlashBank_FullTSOPBank;
            selectFlashBank(target);
        }
    } else {
        strcpy(menuPtr->szCaption, "Flash menu : Unknown device");
        target = FlashBank_NoBank;
    }

    addMenuItem(menuPtr, "HDD/USB", flashFromHDD, NULL);
#ifdef LWIP
    addMenuItemWithValue(menuPtr, "Network", enableNetflash, WebServerOps_BIOSFlash);
#endif
    for (int i = 0; i < 2; ++i) {
        if (tsaHarddiskInfo[i].m_fDriveExists && tsaHarddiskInfo[i].m_fAtapi) {
            addMenuItemWithValue(menuPtr, "CD", flashFromCD, i);
        }
    }
    // The other way around: flash to file.
    addMenuItemWithValue(menuPtr, "Dump BIOS to HDD/USB", dumpBank, target);
    if (Flash_canEraseBank(target)) {
        addMenuItemWithValue(menuPtr, "Erase bank", eraseBank, target);
    }

    ResetDrawChildTextMenu(menuPtr);
}
