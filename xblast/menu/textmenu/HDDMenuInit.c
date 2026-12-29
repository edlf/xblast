// SPDX-License-Identifier: GPL-2.0-or-later

#include "BootFATX.h"
#include "BootIde.h"
#include "CDMenuActions.h"
#include "HDDMenuActions.h"
#include "MenuInits.h"
#include "string.h"
#include <stdlib.h>

void               HDDOperationsMenuDynamic(void* drive);
void               HDDFormatMenuDynamic(void* drive);
void               HDDLockUnlockMenuDynamic(void* drive);

static const char* getDriveText(uint8_t drive) {
    return drive ? "Slave" : "Master";
}

static TEXTMENU* newDriveMenu(const char* caption, uint8_t drive) {
    TEXTMENU* menuPtr = newTextMenu("");

    sprintf(menuPtr->szCaption, "%s : %s", caption, getDriveText(drive));
    return menuPtr;
}

TEXTMENU* DrivesMenuInit(void) {
    TEXTMENU* menuPtr = newTextMenu("Drives");

    for (int i = 0; i < 2; ++i) {
        // If it's not ATAPI, it must be IDE
        if (tsaHarddiskInfo[i].m_fDriveExists && tsaHarddiskInfo[i].m_fAtapi == 0) {
            TEXTMENUITEM* itemPtr = addMenuItemWithValue(menuPtr, getDriveText(i), HDDOperationsMenuDynamic, i);
            strcpy(itemPtr->szParameter, " HDD");
        }
    }

    addMenuItem(menuPtr, "Open tray", CDEject, NULL);
    addMenuItem(menuPtr, "Close tray", CDInject, NULL);

    return menuPtr;
}


void HDDOperationsMenuDynamic(void* drive) {
    const uint8_t           nDriveIndex = *(uint8_t*)drive;
    TEXTMENU*               menuPtr     = newTextMenu("");
    LockUnlockCommonParams* smartParams;
    TEXTMENUITEM*           itemPtr;

    sprintf(menuPtr->szCaption, "%s HDD", getDriveText(nDriveIndex));

    addMenuItemWithValue(menuPtr, "HDD info", DisplayHDDInfo, nDriveIndex);
    // Drive Security feature supported.
    if ((tsaHarddiskInfo[nDriveIndex].m_securitySettings & 0x0001) == 0x0001) {
        addMenuItemWithValue(menuPtr, "Lock/Unlock menu", HDDLockUnlockMenuDynamic, nDriveIndex);
    }

    if (tsaHarddiskInfo[nDriveIndex].m_fHasSMARTcapabilities) {
        smartParams             = malloc(sizeof(LockUnlockCommonParams)); // Shared by both entries.
        smartParams->driveIndex = nDriveIndex;

        addMenuItem(menuPtr, "Read S.M.A.R.T. values", ReadSMARTValues, smartParams);

        itemPtr = addMenuItem(menuPtr, tsaHarddiskInfo[nDriveIndex].m_fSMARTEnabled ? "Disable" : "Enable", AssertSMARTEnableDisable, smartParams);
        strcpy(itemPtr->szParameter, " S.M.A.R.T.");
        smartParams->string1  = itemPtr->szCaption;
        itemPtr->dataPtrAlloc = true; // Signal only once since it's the same struct for both entries.
    }

    addMenuItemWithValue(menuPtr, "Partition info", DisplayPartitionInfo, nDriveIndex);
    addMenuItemWithValue(menuPtr, "Partition format menu", HDDFormatMenuDynamic, nDriveIndex);

    ResetDrawChildTextMenu(menuPtr);
}


void LargeHDDMenuDynamic(void* drive) {
    const uint8_t  nDriveIndex    = *(uint8_t*)drive;
    TEXTMENU*      menuPtr        = newDriveMenu("Large HDD format options", nDriveIndex);

    // Amount of free sectors after standard partitions
    const uint64_t nExtendSectors = FATXGetUsableEnd(nDriveIndex) - SECTOR_EXTEND;

    // If lbacount is not too high to waste space because F: can't get bigger.
    if (nExtendSectors > (SECTORS_SYSTEM + SECTORS_SYSTEM)) {
        addMenuItemWithValue(menuPtr, "F: take all, no G:", FormatDriveFG, nDriveIndex | F_NOG);
    }

    // If we have more than 127GB
    if (nExtendSectors > LBASIZE_137GB) {
        addMenuItemWithValue(menuPtr, "F:, G: Split evenly", FormatDriveFG, nDriveIndex | F_GEQUAL);
    }

    // if lbacount is high enough to create G: partition with a LBA28 capped F: for old bioses
    if (nExtendSectors > (LBASIZE_137GB + SECTORS_SYSTEM)) {
        addMenuItemWithValue(menuPtr, "F: = 120GB, G: takes the rest (legacy)", FormatDriveFG, nDriveIndex | F137_G);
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

    if (tsaHarddiskInfo[drive].m_fHasPartitionTable != 1 || FATXReadPartitionTable(drive, &table) == false) {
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

    // MBR contains standard basic partition entries
    if (tsaHarddiskInfo[drive].m_fHasPartitionTable != -1) {
        addMenuItemWithValue(menuPtr, "Format C drive", FormatDriveC, drive);
        addMenuItemWithValue(menuPtr, "Format E drive", FormatDriveE, drive);
        addExtendedDrives(menuPtr, drive);
        addMenuItemWithValue(menuPtr, "Format cache drives", FormatCacheDrives, drive);

        // If there's enough sectors to make F and/or G drive(s).
        if (tsaHarddiskInfo[drive].m_dwCountSectorsTotal >= (SECTOR_EXTEND + SECTORS_SYSTEM)) {
            addMenuItemWithValue(menuPtr, "Large HDD format", LargeHDDMenuDynamic, drive);
        }
        if (FATXIsTableMissing(drive)) {
            addMenuItemWithValue(menuPtr, "Write partition table", WritePartitionTable, drive);
        }
    } else {
        addMenuItem(menuPtr, "Unsupported partition scheme...", NULL, NULL)->noSelect     = NOSELECTERROR;
        addMenuItem(menuPtr, "XBlast OS will not format this HDD!", NULL, NULL)->noSelect = NOSELECTERROR;
    }
    return menuPtr;
}

void HDDFormatMenuDynamic(void* drive) {
    const uint8_t nDriveIndex = *(uint8_t*)drive;

    do {
        partitionsReplaced = false;
        ResetDrawChildTextMenu(newFormatMenu(nDriveIndex));
    } while (partitionsReplaced);
}

void HDDLockUnlockMenuDynamic(void* drive) {
    const uint8_t           nDriveIndex = *(uint8_t*)drive;
    const char*             action      = (tsaHarddiskInfo[nDriveIndex].m_securitySettings & 0x0002) ? "Unl" : "L"; // Followed by "ock"
    TEXTMENU*               menuPtr     = newDriveMenu("Lock/Unlock menu", nDriveIndex);
    LockUnlockCommonParams* inputParam  = malloc(sizeof(LockUnlockCommonParams)); // Shared by all entries.
    TEXTMENUITEM*           itemPtr;

    inputParam->driveIndex = nDriveIndex;

    itemPtr                = addMenuItem(menuPtr, action, AssertLockUnlock, inputParam);
    strcpy(itemPtr->szParameter, "ock HDD");
    inputParam->string1 = itemPtr->szCaption;

    itemPtr             = addMenuItem(menuPtr, action, AssertLockUnlockFromNetwork, inputParam);
    strcpy(itemPtr->szParameter, "ock HDD from network");
    inputParam->string2   = itemPtr->szCaption;

    itemPtr               = addMenuItem(menuPtr, "Display HDD password", DisplayHDDPassword, inputParam);
    itemPtr->dataPtrAlloc = true; // Signal only once as allocated mem is shared on all entries.

    ResetDrawChildTextMenu(menuPtr);
}
