// SPDX-License-Identifier: GPL-2.0-or-later

#include "HDDLockMenuActions.h"
#include "BootFATX.h"
#include "BootIde.h"
#include "BootVideo.h"
#include "FlashMenuActions.h"
#include "HDDInfoMenuActions.h"
#include "MenuActions.h"
#include "WebServerOps.h"
#include "lib/misc/print.h"
#include "statusMessages.h"
#include "xblast/menu/misc/ConfirmDialog.h"

void updateLockEntries(const LockEntries* entries) {
    const char* action = hasDrivePassword(entries->driveId) ? "Unlock" : "Lock";

    sprintf(entries->text, "%s HDD", action);
    sprintf(entries->networkText, "%s HDD from network", action);
}

void toggleHDDLock(void* lockEntries) {
    const LockEntries* entries = lockEntries;

    if (hasDrivePassword(entries->driveId)) {
        UnlockHDD(entries->driveId, true, &eeprom);
    } else {
        LockHDD(entries->driveId, true, &eeprom);
    }
    updateLockEntries(entries);
}

void toggleHDDLockFromNetwork(void* lockEntries) {
    const LockEntries* entries   = lockEntries;
    WebServerOps       operation = entries->driveId == 0 ? WebServerOps_HDD0Lock : WebServerOps_HDD1Lock;

    enableNetflash(&operation);
    updateLockEntries(entries);
}

static void printPassword(const uint8_t password[DRIVE_PASSWORD_LENGTH]) {
    textColor = getTheme()->selected;
    for (int i = 0; i < DRIVE_PASSWORD_LENGTH; i += 5) {
        centerScreenPrintk(textY, "\2%02x %02x %02x %02x %02x\n", password[i], password[i + 1], password[i + 2], password[i + 3], password[i + 4]);
    }
}

bool LockHDD(int driveId, bool isInteractive, const EEPROMDATA* source) {
    uint8_t password[DRIVE_PASSWORD_LENGTH];

    if (isInteractive && ConfirmDialog("Confirm Lock HDD?") == false) {
        return false;
    }

    if (CalculateDrivePassword(driveId, password, source) == false) {
        printk("Unable to calculate drive password - eeprom corrupt?");
        UIFooter();
        return false;
    }

    if (isInteractive) {
        centerScreenPrintk(textY, "\n\n\nXBlast OS locks drives with a master password of\n\n\"\2TEAMASSEMBLY\2\"\n\n"
                                  "Please remember this as it could save your drive!\n\n"
                                  "The normal password (user password) the drive is\nbeing locked with is as follows:\n\n");
        printPassword(password);

        textColor = getTheme()->text;
        centerScreenPrintk(textY, "\nLocking drive");
        dots();
    }

    if (BootIdeSetPassword(driveId, password)) {
        centerScreenPrintk(textY, "\nLocking drive failed");
        printErrorMark();
        UIFooter();
        return false;
    }

    if (isInteractive) {
        centerScreenPrintk(textY, "\nMake a note of the password above.");
        UIFooter();
    }
    return true;
}

// Unlocks the drive if it's still locked, and removes its password
static bool removePassword(int driveId, const uint8_t password[DRIVE_PASSWORD_LENGTH]) {
    if (isDriveLocked(driveId) && BootIdeSendPassword(driveId, IDE_CMD_SECURITY_UNLOCK, password, false)) {
        printk("\n\nUnlock drive failed. Supplied EEPROM is not good!");
        return false;
    }

    if (BootIdeSendPassword(driveId, IDE_CMD_SECURITY_DISABLE, password, false)) {
        printk("\n\nUnlock drive failed.");
        printk("\nPassword used was:");
        for (int i = 0; i < DRIVE_PASSWORD_LENGTH; i++) {
            printk(" %02X", password[i]);
        }
        return false;
    }
    return true;
}

// Same, with the known master passwords
static bool removePasswordWithMaster(int driveId) {
    static const char* const passwords[] = {
        "TEAMASSEMBLY",
        "XBOXSCENE",
        "Seagate                         ",
        "WDCWDCWDCWDCWDCWDCWDCWDCWDCWDCW", // WDCWDCWDCWDCWDCWDCWDCWDCWDCWDCWD might also be valid. From personal experience WDCWDCWDCWDCWDCWDCWDCWDCWDCWDCW is more common.
    };

    printk("\nTrying Master Password unlock.");
    for (int i = 0; i < sizeof(passwords) / sizeof(passwords[0]); i++) {
        if (isDriveLockedOut(driveId)) {
            printk("\nDrive is locked out. No further unlock attempts possible.\nPower cycle console to reset HDD state.\n");
            break;
        }
        if (BootIdeSendPassword(driveId, IDE_CMD_SECURITY_UNLOCK, passwords[i], true) == 0) {
            BootIdeSendPassword(driveId, IDE_CMD_SECURITY_DISABLE, passwords[i], true);
            printk("\nUnlock Using Master Password %s successful.\n", passwords[i]);
            return true;
        }
        printk("\nMaster Password(%s) Unlock failed...", passwords[i]);
    }

    printk("\nMaster Password Unlock failed.\nNo suitable password found.\n");
    return false;
}

bool UnlockHDD(int driveId, bool isInteractive, const EEPROMDATA* source) {
    uint8_t password[DRIVE_PASSWORD_LENGTH];
    bool    hasPassword, needsMaster;
    bool    isUnlocked = false;

    if (isDriveLockedOut(driveId)) { // Too many wrong passwords
        centerScreenPrintk(textY, "\n\n\n\n\n\2Drive is now locked out.\n\2Reboot system to reset\n\2HDD unlock capabilities.");
        UIFooter();
        return false;
    }

    if (isInteractive && ConfirmDialog("Confirm Unlock HDD?") == false) {
        return false;
    }

    hasPassword = CalculateDrivePassword(driveId, password, source);
    if (hasPassword == false) {
        printk("\n\n\n\n\nUnable to calculate drive password - eeprom corrupt?");
    }

    // The password from the EEPROM of the console was already tried when it started
    needsMaster = isDriveLocked(driveId) && source == &eeprom;
    if (needsMaster) {
        printk("\n\nSomething's wrong with the drive!");
        if (BootIdeCanVendorUnlock(driveId)) {
            printk("\nTrying to read the password from the drive.");
            isUnlocked = BootIdeVendorUnlock(driveId);
        }
        if (isUnlocked) {
            printk("\nRead the password from the drive and unlocked it.");
        } else {
            printk("\nJumping to Master Password Unlock sequence.");
            isUnlocked = removePasswordWithMaster(driveId);
        }
    } else if (hasPassword) {
        isUnlocked = removePassword(driveId, password);
    }

    if (isUnlocked && FATXCheckBRFR(driveId)) { // It can be read now
        driveInfo[driveId].hasPartitionTable = FATXCheckMBR(driveId);
    }

    if (isUnlocked && needsMaster) {
        UIFooter(); // Always, to show which password it was
    } else if (isInteractive) {
        if (isUnlocked) {
            centerScreenPrintk(textY, "\n\n\nThis drive is now unlocked.");
        }
        UIFooter();
    }
    return isUnlocked;
}

void DisplayHDDPassword(void* drive) {
    const uint8_t driveId = *(uint8_t*)drive;
    uint8_t       password[DRIVE_PASSWORD_LENGTH];

    showDriveHeader("HDD password", driveId);
    textColor = getTheme()->text;

    if (CalculateDrivePassword(driveId, password, &eeprom)) {
        centerScreenPrintk(textY, "\nThe normal password (user password) for this\nXbox/Drive combination is as follows:\n\n");
        printPassword(password);
    } else {
        centerScreenPrintk(textY, "\nUnable to calculate drive password - eeprom corrupt?");
    }
    UIFooter();
}
