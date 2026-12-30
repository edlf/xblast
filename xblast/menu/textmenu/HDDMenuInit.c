// SPDX-License-Identifier: GPL-2.0-or-later

#include "BootFATX.h"
#include "BootIde.h"
#include "CDMenuActions.h"
#include "HDDFormatMenuActions.h"
#include "HDDInfoMenuActions.h"
#include "HDDLockMenuActions.h"
#include "HDDSpeedTest.h"
#include "MenuInits.h"
#include "SMARTMenuActions.h"
#include "string.h"
#include <stdlib.h>

void             HDDOperationsMenuDynamic(void* drive);
void             HDDFormatMenuDynamic(void* drive);
void             HDDLockUnlockMenuDynamic(void* drive);

static TEXTMENU* newDriveMenu(const char* caption, uint8_t drive) {
    TEXTMENU* menuPtr = newTextMenu("");

    sprintf(menuPtr->szCaption, "%s : %s", caption, getDriveName(drive));
    return menuPtr;
}

TEXTMENU* DrivesMenuInit(void) {
    TEXTMENU* menuPtr = newTextMenu("Drives");

    for (int i = 0; i < 2; ++i) {
        // If it's not ATAPI, it must be IDE
        if (isHardDrive(i)) {
            TEXTMENUITEM* itemPtr = addMenuItemWithValue(menuPtr, getDriveName(i), HDDOperationsMenuDynamic, i);
            strcpy(itemPtr->szParameter, " HDD");
        }
    }

    addMenuItem(menuPtr, "Open tray", CDEject, NULL);
    addMenuItem(menuPtr, "Close tray", CDInject, NULL);

    return menuPtr;
}

void HDDOperationsMenuDynamic(void* drive) {
    const uint8_t driveId = *(uint8_t*)drive;
    TEXTMENU*     menuPtr = newTextMenu("");

    sprintf(menuPtr->szCaption, "%s HDD", getDriveName(driveId));

    addMenuItemWithValue(menuPtr, "HDD info", DisplayHDDInfo, driveId);
    // Drive Security feature supported.
    if (hasDriveSecurity(driveId)) {
        addMenuItemWithValue(menuPtr, "Lock/Unlock menu", HDDLockUnlockMenuDynamic, driveId);
    }

    if (driveInfo[driveId].hasSMART) {
        SMARTEntry*   entry = allocateForMenu(sizeof(SMARTEntry));
        TEXTMENUITEM* itemPtr;

        addMenuItemWithValue(menuPtr, "Read S.M.A.R.T. values", ReadSMARTValues, driveId);
        itemPtr               = addMenuItem(menuPtr, "", toggleSMART, entry);
        itemPtr->dataPtrAlloc = true;

        entry->driveId        = driveId;
        entry->text           = itemPtr->szCaption;
        updateSMARTEntry(entry);
    }

    addMenuItemWithValue(menuPtr, "Partition info", DisplayPartitionInfo, driveId);
    addMenuItemWithValue(menuPtr, "Partition format menu", HDDFormatMenuDynamic, driveId);
    if (isDriveLocked(driveId) == false) {
        addMenuItemWithValue(menuPtr, "Speed test", TestHDDSpeed, driveId);
    }

    ResetDrawChildTextMenu(menuPtr);
}

void LargeHDDMenuDynamic(void* drive) {
    const uint8_t  driveId        = *(uint8_t*)drive;
    TEXTMENU*      menuPtr        = newDriveMenu("Large HDD format options", driveId);

    // Amount of free sectors after standard partitions
    const uint64_t nExtendSectors = FATXGetUsableEnd(driveId) - SECTOR_EXTEND;

    // If lbacount is not too high to waste space because F: can't get bigger.
    if (nExtendSectors > (SECTORS_SYSTEM + SECTORS_SYSTEM)) {
        addMenuItemWithValue(menuPtr, "F: take all, no G:", FormatOnlyF, driveId);
    }

    // If we have more than 127GB
    if (nExtendSectors > LBASIZE_137GB) {
        addMenuItemWithValue(menuPtr, "F:, G: Split evenly", FormatEqualFAndG, driveId);
    }

    // if lbacount is high enough to create G: partition with a LBA28 capped F: for old bioses
    if (nExtendSectors > (LBASIZE_137GB + SECTORS_SYSTEM)) {
        addMenuItemWithValue(menuPtr, "F: = 120GB, G: takes the rest (legacy)", Format120GBFAndG, driveId);
    }

    ResetDrawChildTextMenu(menuPtr);

    // The format menu has other entries now. Close it, HDDFormatMenuDynamic opens a new one.
    if (partitionsReplaced) {
        breakOutOfMenu = 1;
    }
}

// F:, G:, H:... if they are in the partition table
static void addExtendedDrives(TEXTMENU* menuPtr, uint8_t drive) {
    XboxPartitionTable table;
    char               caption[20];

    if (driveInfo[drive].hasPartitionTable == false || FATXReadPartitionTable(drive, &table) == false) {
        return;
    }
    for (int i = FATX_FIRST_EXTENDED_PARTITION; i < XboxPartitionTableEntryCount; i++) {
        if (FATXIsExtendedPartition(drive, &table, i)) {
            sprintf(caption, "Format %c drive", FATXGetExtendedLetter(i));
            addMenuItemWithValue(menuPtr, caption, FormatExtendedDrive, drive | (i << 4));
        }
    }
}

static TEXTMENU* newFormatMenu(uint8_t drive) {
    TEXTMENU* menuPtr = newDriveMenu("Partition format menu", drive);

    addMenuItemWithValue(menuPtr, "Format C drive", FormatDriveC, drive);
    addMenuItemWithValue(menuPtr, "Format E drive", FormatDriveE, drive);
    addExtendedDrives(menuPtr, drive);
    addMenuItemWithValue(menuPtr, "Format cache drives", FormatCacheDrives, drive);

    // If there's enough sectors to make F and/or G drive(s).
    if (driveInfo[drive].sectorCount >= (SECTOR_EXTEND + SECTORS_SYSTEM)) {
        addMenuItemWithValue(menuPtr, "Large HDD format", LargeHDDMenuDynamic, drive);
    }
    if (FATXIsTableMissing(drive)) {
        addMenuItemWithValue(menuPtr, "Write partition table", WritePartitionTable, drive);
    }
    return menuPtr;
}

void HDDFormatMenuDynamic(void* drive) {
    const uint8_t driveId = *(uint8_t*)drive;

    do {
        partitionsReplaced = false;
        ResetDrawChildTextMenu(newFormatMenu(driveId));
    } while (partitionsReplaced);
}

void HDDLockUnlockMenuDynamic(void* drive) {
    const uint8_t driveId     = *(uint8_t*)drive;
    TEXTMENU*     menuPtr     = newDriveMenu("Lock/Unlock menu", driveId);
    LockEntries*  entries     = allocateForMenu(sizeof(LockEntries)); // For the first two
    TEXTMENUITEM* lockItem    = addMenuItem(menuPtr, "", toggleHDDLock, entries);
    TEXTMENUITEM* networkItem = addMenuItem(menuPtr, "", toggleHDDLockFromNetwork, entries);

    lockItem->dataPtrAlloc    = true; // Only one of them frees it
    entries->driveId          = driveId;
    entries->text             = lockItem->szCaption;
    entries->networkText      = networkItem->szCaption;
    updateLockEntries(entries);

    addMenuItemWithValue(menuPtr, "Display HDD password", DisplayHDDPassword, driveId);

    ResetDrawChildTextMenu(menuPtr);
}
