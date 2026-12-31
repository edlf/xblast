// SPDX-License-Identifier: GPL-2.0-or-later

#include "ToolsMenuActions.h"
#include "BootIde.h"
#include "EepromEditMenuActions.h"
#include "HDDLockMenuActions.h"
#include "MenuActions.h"
#include "MenuInits.h"
#include "ModchipRegisters.h"
#include "ResetMenuActions.h"
#include "lib/misc/print.h"
#include "string.h"
#include "xblast/menu/misc/ConfirmDialog.h"
#include "xblast/menu/misc/DumpFile.h"
#include "xblast/modchip/ModchipControl.h"
#include "xblast/settings/xblastSettingsImportExport.h"
#include <stdlib.h>

bool        systemSettingsReplaced = false;
bool        eepromBackupReplaced   = false;

// Some entries need a backup. Close the menu, EepromMenuDynamic opens a new one.
static void refreshEepromMenu(void) {
    eepromBackupReplaced = true;
    breakOutOfMenu       = 1;
}

void saveEEPromToFlash(void* ignored) {
    const bool hasBackup = decryptEEPROMData(&xblastSettings.bakeeprom, NULL) != EEPROM_EncryptInvalid;

    if (hasBackup == false || ConfirmDialog("Overwrite back up EEProm content?")) {
        memcpy(&xblastSettings.bakeeprom, &eeprom, sizeof(EEPROMDATA));
        UiHeader("Back up to flash successful");
        UIFooter();
        refreshEepromMenu();
    }
}

// The copy that is changed by loading or editing. Returns false if there is no memory for it.
static bool createEditedEEPROM(void) {
    editeeprom = malloc(sizeof(EEPROMDATA));
    if (editeeprom == NULL) {
        UiHeader("Not enough memory.");
        UIFooter();
        return false;
    }
    return true;
}

void restoreEEPromFromFlash(void* ignored) {
    if (createEditedEEPROM() == false) {
        return;
    }

    if (loadEEPROMImage((uint8_t*)&xblastSettings.bakeeprom, sizeof(EEPROMDATA), false)) {
        replaceEEPROMContentFromBuffer(editeeprom);
    }

    free(editeeprom);
    editeeprom = NULL;
}

#ifdef DEV_FEATURES
void eraseEEPromFromFlash(void* ignored) {
    memset(&xblastSettings.bakeeprom, 0xFF, sizeof(EEPROMDATA));
    UiHeader("EEPROM backup on modchip erased.");
    UIFooter();
    refreshEepromMenu();
}
#endif

// What is in the chip, without the changes that aren't saved yet.
void dumpEEPROM(void* ignored) {
    saveDump("eeproms", "eeprom", (const uint8_t*)&origEeprom, sizeof(EEPROMDATA));
}

void warningDisplayEepromEditMenu(void* ignored) {
    if (ConfirmDialog("Use these tools at your own risk!") && createEditedEEPROM()) {
        memcpy(editeeprom, &eeprom, sizeof(EEPROMDATA)); // Initial copy into edition buffer.
        ResetDrawChildTextMenu(eepromEditMenuDynamic());
        free(editeeprom);
        editeeprom = NULL;
    }
}

// The values on screen are out of date. Close the menu, SystemMenuDynamic opens a new one.
static void refreshSystemMenu(void) {
    systemSettingsReplaced = true;
    breakOutOfMenu         = 1;
}

void wipeEEPromUserSettings(void* ignored) {
    if (ConfirmDialog("Reset user EEProm settings(safe)?")) {
        EepromResetUserSettings();
        UiHeader("User EEPROM settings reset");
        UIFooter();
        refreshSystemMenu();
    }
}

// I2CTransmitWord() is now i2cWriteByte(), I2CTransmitByteGetReturn() is i2cReadByte(), and I2CRebootQuick() is smcRebootQuick().
/*
void TSOPRecoveryReboot(void *ignored){
    if (ConfirmDialog("Confirm reboot in TSOP recovery mode?")) {
        WriteToIO(XODUS_CONTROL, RELEASED0 | GROUNDA15);
        WriteToIO(XBLAST_CONTROL, BNKOS);   //Make sure A19 signal is not controlled.
        BootFlashSaveOSSettings();
        assertWriteEEPROM();
        I2CTransmitWord(0x10, 0x1b00 + ( I2CTransmitByteGetReturn(0x10, 0x1b) | 0x04 )); // set noani-bit
        I2CRebootQuick();        //Retry
        while(1);
    }
}
*/
#ifdef DEV_FEATURES
void saveXBlastcfg(void* ignored) {
    if (ConfirmDialog("Write C:\\XBlast\\xblast.cfg?")) {
        switch (saveSettingsFile()) {
        case CFGResult_OK:
            UiHeader("Success");
            printk("\nSettings saved to \"C:\\XBlast\\xblast.cfg\".");
            break;
        case CFGResult_NoPartition:
            UiHeader("Error");
            printk("\nUnable to open partition. Is drive formatted?");
            break;
        default:
            UiHeader("Error");
            printk("\nUnable to write \"C:\\XBlast\\xblast.cfg\". Is drive full?");
            break;
        }
        UIFooter();
    }
}
#endif

void loadXBlastcfg(void* ignored) {
    CFGResult      result;
    XBlastSettings tempSettings;

    if (ConfirmDialog("Restore settings from \"xblast.cfg\"?") == false) {
        return;
    }

    result = readSettingsFile(&tempSettings);
    if (result == CFGResult_OK) {
        importNewSettingsFromCFGLoad(&tempSettings);
        refreshSystemMenu();
        UiHeader("Success.");
        printk("\nSettings loaded from \"C:\\XBlast\\xblast.cfg\".");
    } else {
        UiHeader("Error");
        switch (result) {
        default:
            break;
        case CFGResult_NoPartition:
            printk("\nUnable to open partition. Is drive formatted?");
            break;
        case CFGResult_NoFile:
            printk("\nFile \"C:\\XBlast\\xblast.cfg\" not found.");
            break;
        case CFGResult_ReadError:
            printk("\nUnable to open \"C:\\XBlast\\xblast.cfg\".");
            break;
        }
    }
    UIFooter();
}

const char* getForcedBankText(void) {
    switch (A19controlModBoot) {
    case BNKTSOPSPLIT0:
        return "Bank0";
    case BNKTSOPSPLIT1:
        return "Bank1";
    default:
        return "No";
    }
}

static void changeForcedBank(char* text, int direction) {
    static const uint32_t banks[] = {BNKFULLTSOP, BNKTSOPSPLIT0, BNKTSOPSPLIT1};

    A19controlModBoot             = getNextChoice(banks, sizeof(banks) / sizeof(banks[0]), A19controlModBoot, direction);
    strcpy(text, getForcedBankText());
}

void nextA19controlModBootValue(void* itemPtr) {
    changeForcedBank(itemPtr, 1);
}

void prevA19controlModBootValue(void* itemPtr) {
    changeForcedBank(itemPtr, -1);
}

// Drives have to be unlocked with the old HDD key, and locked again with the new one
void replaceEEPROMContentFromBuffer(const EEPROMDATA* eepromPtr) {
    bool mustLock[2]   = {false, false};
    bool isStillLocked = false;
    bool isConfirmed   = true;

    for (int i = 0; i < 2; i++) {
        if (isHardDrive(i) && hasDrivePassword(i)) {
            if (UnlockHDD(i, false, &eeprom)) {
                mustLock[i] = true;
            } else {
                isStillLocked = true;
            }
        }
        debugSPIPrint(DEBUG_GENERAL_UI, "Drive %u: must be locked again=%u\n", i, mustLock[i]);
    }

    if (isStillLocked) {
        isConfirmed = ConfirmDialog("Drive(s) still locked\n\2Continue anyway?");
    }

    if (isConfirmed) {
        memcpy(&eeprom, eepromPtr, sizeof(EEPROMDATA));

        UiHeader("Saved EEPROM image");
        printk("\n\nModified buffer has been saved to main EEPROM buffer.\nPressing \'B\' will program EEPROM chip and restart the console.\nPressing Power button will cancel EEPROM chip write.\n\n\n");
        UIFooter();

        // The new HDDKey must be in the chip before drives are locked with it. The other way around, powering
        // off at the prompt above would leave drives locked with a key that's stored nowhere.
        assertWriteEEPROM();

        for (int i = 0; i < 2; i++) {
            if (mustLock[i]) {
                debugSPIPrint(DEBUG_GENERAL_UI, "Relocking drive %u with new HDDKey\n", i);
                LockHDD(i, false, &eeprom);
            }
        }
        SlowReboot(NULL);
        SlowRebootNoSave(NULL); // Settings weren't saved. EEPROM is already written, restart anyway.
        while (1)
            ;
    } else {
        UiHeader("Operation aborted");
        printk("\n\nError unlocking drives with previous key.");
        printk("\nActual EEPROM has NOT been changed.");
        printk("\nPlease manually unlock all connected HDDs\nbefore modifying EEPROM content.");
        UIFooter();
    }
}
