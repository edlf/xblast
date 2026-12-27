/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/
#include "HDDMenuActions.h"
#include "BootFATX.h"
#include "BootIde.h"
#include "FlashMenuActions.h"
#include "Gentoox.h"
#include "MenuActions.h"
#include "TextMenu.h"
#include "WebServerOps.h"
#include "boot.h"
#include "lib/cromwell/cromString.h"
#include "lib/time/timeManagement.h"
#include "lpcmod_v1.h"
#include "menu/misc/ConfirmDialog.h"
#include "string.h"
#include "video.h"

void AssertLockUnlock(void *customStructPtr) {
    LockUnlockCommonParams *tempItemPtr = (LockUnlockCommonParams *)customStructPtr;
    unsigned char           nIndexDrive = tempItemPtr->driveIndex;

    if ((tsaHarddiskInfo[nIndexDrive].m_securitySettings & 0x0002) == 0x0002) // Drive is already locked
    {
        UnlockHDD(nIndexDrive, 1, (unsigned char *)&eeprom, true); // 1 is for verbose
    } else {
        LockHDD(nIndexDrive, 1, (unsigned char *)&eeprom); // 1 is for verbose
    }

    if ((tsaHarddiskInfo[nIndexDrive].m_securitySettings & 0x0002) == 0x0002) {
        sprintf(tempItemPtr->string1, "Unl");
        sprintf(tempItemPtr->string2, "Unl");

    } else {
        sprintf(tempItemPtr->string1, "L");
        sprintf(tempItemPtr->string2, "L");
    }
}

void AssertLockUnlockFromNetwork(void *customStructPtr) {
    LockUnlockCommonParams *tempItemPtr = (LockUnlockCommonParams *)customStructPtr;
    unsigned char           nIndexDrive = tempItemPtr->driveIndex;
    WebServerOps            temp        = WebServerOps_HDD1Lock;

    if (nIndexDrive == 0) {
        temp = WebServerOps_HDD0Lock;
    }

    enableNetflash((void *)&temp);

    if ((tsaHarddiskInfo[nIndexDrive].m_securitySettings & 0x0002) == 0x0002) {
        sprintf(tempItemPtr->string1, "Unl");
        sprintf(tempItemPtr->string2, "Unl");

    } else {
        sprintf(tempItemPtr->string1, "L");
        sprintf(tempItemPtr->string2, "L");
    }
}

bool LockHDD(int nIndexDrive, bool verbose, unsigned char *eepromPtr) {
    unsigned char password[20];
    unsigned      uIoBase = tsaHarddiskInfo[nIndexDrive].m_fwPortBase;
    int           i;

    if (eepromPtr == NULL) {
        printk("\n\n\n\n\n");
        goto endExec;
    }

    if (verbose) {
        if (ConfirmDialog("Confirm Lock HDD?", 1)) {
            return false;
        }
    }

    if (CalculateDrivePassword(nIndexDrive, password, eepromPtr)) {
        printk("           Unable to calculate drive password - eeprom corrupt?");
        UIFooter();
        return false;
    }

    if (verbose) {
        printk("\n\n\n           XBlast OS locks drives with a master password of\n\n           \"\2TEAMASSEMBLY\2\"\n\n\n           Please remember this ");
        printk("as it could save your drive!\n\n");
        printk("           The normal password (user password) the drive is\n           being locked with is as follows:\n\n");
        printk("                              ");

        VIDEO_ATTR = 0xffef37;
        for (i = 0; i < 20; i++) {
            printk("\2%02x \2", password[i]);
            if ((i + 1) % 5 == 0) {
                printk("\n\n                              ");
            }
        }

        VIDEO_ATTR = 0xffffff;
        printk("\n           Locking drive");
        dots();
    }

    if (DriveSecurityChange(uIoBase, nIndexDrive, IDE_CMD_SECURITY_SET_PASSWORD, password)) {
    endExec:
        printk("\n           Locking drive failed");
        cromwellError();
        UIFooter();
        return false;
    }

    if (verbose) {
        printk("           Make a note of the password above.\n");
        UIFooter();
    }

    return true;
}

int UnlockHDD(int nIndexDrive, bool verbose, unsigned char *eepromPtr, bool internalEEPROM) {
    unsigned char userPassword[21];
    int           result = -1; // Start assuming not good.
    int           i;

    if (eepromPtr == NULL) {
        printk("\n\n\n\n\n           Security disable failed. No EEPROM data supplied!");
        goto endExec;
    }


    if (tsaHarddiskInfo[nIndexDrive].m_securitySettings & 0x0010) // Unlock attempt counter expired
    {
        printk("\n\n\n\n\n           \2Drive is now locked out.\n           \2Reboot system to reset\n           \2HDD unlock capabilities.\n\n");
        UIFooter();
        return -1;
    }

    if (verbose) {
        if (ConfirmDialog("Confirm Unlock HDD?", true)) {
            return false;
        }
    }

    memset(userPassword, 0, sizeof(userPassword));
    if (CalculateDrivePassword(nIndexDrive, userPassword, eepromPtr)) {
        printk("\n\n\n\n\n           Unable to calculate drive password - eeprom corrupt?");
        // The master password sequence below doesn't depend on it.
        if (!internalEEPROM || (tsaHarddiskInfo[nIndexDrive].m_securitySettings & 0x0004) == 0) {
            goto endExec;
        }
    }
    userPassword[20] = '\0';

    // HDD security has been disable (ie already have access?)
    if ((tsaHarddiskInfo[nIndexDrive].m_securitySettings & 0x0004) == 0x0004) {
        // Do not try Master password unlock if eeprom pointer isn't pointing to internal eeprom image.
        if (internalEEPROM) {
            printk("\n\n           Something's wrong with the drive!\n           Jumping to Master Password Unlock sequence.");

            if (masterPasswordUnlockSequence(nIndexDrive)) {
                result  = 0; // Sucess
                verbose = true;
            } else {
                result = -1;
            }

            goto endExec;
        } else {
            if (HDD_SECURITY_SendATACommand(nIndexDrive, IDE_CMD_SECURITY_UNLOCK, (char *)userPassword, false)) {
                printk("\n\n           Unlock drive failed. Supplied EEPROM is not good!");
                result = -1;

                goto endExec;
            }
        }
    }


    if (HDD_SECURITY_SendATACommand(nIndexDrive, IDE_CMD_SECURITY_DISABLE, (char *)userPassword, false)) {
        printk("\n\n           Unlock drive failed.");
        printk("\n           Password used was:");

        for (i = 0; i < 20; i++) {
            printk(" %02X", userPassword[i]);
        }
        result = -1;

        goto endExec;
    } else {
        result = 0;
    }

    if (result == 0) {
        // Unlock successful, read if there's a MBR, only if FATX formatted drive.
        if (FATXCheckFATXMagic(nIndexDrive)) {
            // report on the MBR-ness of the drive contents
            tsaHarddiskInfo[nIndexDrive].m_fHasPartitionTable = FATXCheckMBR(nIndexDrive);
        }
        if (verbose) {
            printk("\n\n\n           This drive is now unlocked.\n\n");
        }
    }

endExec:
    if (verbose) {
        UIFooter();
    }

    return result;
}

bool masterPasswordUnlockSequence(int nIndexDrive) {
    unsigned char i;
    const char   *MasterPasswordList[] =
        {
            "TEAMASSEMBLY",
            "XBOXSCENE",
            "Seagate                         ",
            "WDCWDCWDCWDCWDCWDCWDCWDCWDCWDCW" // WDCWDCWDCWDCWDCWDCWDCWDCWDCWDCWD might also be valid. From personal experience WDCWDCWDCWDCWDCWDCWDCWDCWDCWDCW is more common.
        };
    printk("\n           Trying Master Password unlock.");

    for (i = 0; i < 4; i++) {
        if ((tsaHarddiskInfo[nIndexDrive].m_securitySettings & 0x0010) == false) // Drive is not locked out.
        {
            if (HDD_SECURITY_SendATACommand(nIndexDrive, IDE_CMD_SECURITY_UNLOCK, (char *)MasterPasswordList[i], true)) {
                printk("\n           Master Password(%s) Unlock failed...", MasterPasswordList[i]);
            } else {
                HDD_SECURITY_SendATACommand(nIndexDrive, IDE_CMD_SECURITY_DISABLE, (char *)MasterPasswordList[i], true);
                printk("\n           Unlock Using Master Password %s successful.\n", MasterPasswordList[i]);

                return true;
            }
        } else {
            printk("\n           Drive is locked out. No further unlock attempts possible.\n           Power cycle console to reset HDD state.\n");
            break;
        }
    }

    printk("\n          Master Password Unlock failed.\n          No suitable password found.\n");
    return false;
}


void DisplayHDDPassword(void *customString) {
    unsigned char nIndexDrive = ((LockUnlockCommonParams *)customString)->driveIndex;
    unsigned char password[20];
    int           i;

    printk("\n\n\n           Calculating password");
    dots();

    if (CalculateDrivePassword(nIndexDrive, password, (unsigned char *)&eeprom)) {
        cromwellError();
        wait_ms(2000);
        return;
    }

    cromwellSuccess();

    printk("           The normal password (user password) for this Xbox/Drive combination\n           is as follows:\n\n");
    printk("                              ");

    VIDEO_ATTR = 0xffef37;
    for (i = 0; i < 20; i++) {
        printk("\2%02x \2", password[i]);
        if ((i + 1) % 5 == 0) {
            printk("\n\n                              ");
        }
    }

    UIFooter();
}

void FormatCacheDrives(void *driveId) {
    unsigned char nIndexDrive = *(unsigned char *)driveId;

    if (ConfirmDialog("Confirm format cache drives?", 1)) {
        return; // Cancel operation.
    }

    UiHeader("Format cache drives");
    FATXFormatCacheDrives(nIndexDrive, 1); //'1' for verbose
    UIFooter();
}

void FormatDriveC(void *driveId) {
    unsigned char nIndexDrive = *(unsigned char *)driveId;

    if (ConfirmDialog("Confirm format C: drive?", 1)) {
        return; // Cancel operation.
    }

    UiHeader("Format C: drive"); //'1' for verbose
    FATXFormatDriveC(nIndexDrive, 1);
    UIFooter();
}

void FormatDriveE(void *driveId) {
    unsigned char nIndexDrive = *(unsigned char *)driveId;

    if (ConfirmDialog("Confirm format E: drive?", 1)) {
        return; // Cancel operation.
    }

    UiHeader("Format E: drive"); //'1' for verbose
    FATXFormatDriveE(nIndexDrive, 1);
    UIFooter();
}

void DisplayHDDInfo(void *driveId) {
    const unsigned char nIndexDrive = *(unsigned char *)driveId;

    UiHeader(nIndexDrive ? "HDD info : Slave" : "HDD info : Master");
    VIDEO_ATTR = 0xffffffff;

    printk("\n           Model : %s", tsaHarddiskInfo[nIndexDrive].m_szIdentityModelNumber);
    printk("\n           Serial : %s", tsaHarddiskInfo[nIndexDrive].m_szSerial);
    printk("\n           Firmware : %s", tsaHarddiskInfo[nIndexDrive].m_szFirmware);
    printk("\n           Capacity : %uGB", (unsigned int)(tsaHarddiskInfo[nIndexDrive].m_dwCountSectorsTotal / (2 * 1024 * 1024))); // In GB
    printk("\n           Sectors : %u ", (unsigned int)tsaHarddiskInfo[nIndexDrive].m_dwCountSectorsTotal);
    printk("\n           Sector size : %u logical, %u physical", tsaHarddiskInfo[nIndexDrive].m_dwLogicalSectorSize, tsaHarddiskInfo[nIndexDrive].m_dwPhysicalSectorSize);
    if (tsaHarddiskInfo[nIndexDrive].m_bCableConductors != 0) {
        printk("\n           # conductors : %u ", tsaHarddiskInfo[nIndexDrive].m_bCableConductors);
    } else {
        printk("\n           # conductors : Unknown");
    }
    printk("\n           Type : %s", tsaHarddiskInfo[nIndexDrive].m_fSATA ? "SATA" : "IDE");
    printk("\n           Lock Status : %s ", ((tsaHarddiskInfo[nIndexDrive].m_securitySettings & 0x0002) == 0x0002) ? "Locked" : "Unlocked");

    UIFooter();
}

void DisplayPartitionInfo(void *driveId) {
    const unsigned char       nIndexDrive = *(unsigned char *)driveId;
    unsigned char             MBRBuffer[512];
    const XboxPartitionTable *mbr = (const XboxPartitionTable *)MBRBuffer;

    UiHeader(nIndexDrive ? "Partition info : Slave" : "Partition info : Master");
    VIDEO_ATTR = 0xffffffff;

    printk("\n           FATX Formatted? : %s ", tsaHarddiskInfo[nIndexDrive].m_enumDriveType == EDT_XBOXFS ? "Yes" : "No");
    printk("\n           Xbox MBR on HDD? : %s", tsaHarddiskInfo[nIndexDrive].m_fHasPartitionTable ? "Yes" : "No");
    printk("\n");

    if (tsaHarddiskInfo[nIndexDrive].m_fHasPartitionTable == 0) {
        printk("\n           No partition table to display.");
    } else if (BootIdeReadSector(nIndexDrive, MBRBuffer, 0x00, 0, 512)) {
        printk("\n           Unable to read MBR sector...");
    } else {
        for (int i = 0; i < XboxPartitionTableEntryCount; i++) {
            const XboxPartitionTableEntry *entry = &mbr->TableEntries[i];

            if (entry->Name[0] != ' ' && entry->LBAStart != 0) { // Valid partition entry only
                const uint64_t size = ((uint64_t)entry->LBASize_high << 32) | entry->LBASize;
                char           name[sizeof(entry->Name) + 1];

                memcpy(name, entry->Name, sizeof(entry->Name)); // Not always terminated
                name[sizeof(entry->Name)] = '\0';

                printk("\n           %02d: %s", i, name);
                printk("\n                   Active: %s", entry->Flags == PE_PARTFLAGS_IN_USE ? "Yes" : "No");
                printk("    Size: %uMB   Cluster: %uKB", (unsigned int)(size / 2048), CalculateClusterSize(size));
            }
        }
    }

    UIFooter();
}

void FormatDriveFG(void *driveId) {
    const unsigned char nDriveIndex  = (*(unsigned char *)driveId) & 0x0f;
    const unsigned char formatOption = (*(unsigned char *)driveId) & 0xf0;
    uint64_t            fsize, gstart = SECTOR_EXTEND, gsize = 0;
    char                buffer[512]; // Multi purpose
    XboxPartitionTable *mbr            = (XboxPartitionTable *)buffer;

    uint64_t            nExtendSectors = tsaHarddiskInfo[nDriveIndex].m_dwCountSectorsTotal - SECTOR_EXTEND;

    // Clamp hdd size to the max of LBA48
    if (nExtendSectors > LBA_MAX_SIZE) {
        nExtendSectors = LBA_MAX_SIZE;
    }

    switch (formatOption) {
    case F_GEQUAL:
        // Split amount of sectors evenly on 2 partitions
        if (nExtendSectors % 2) // Odd number of sectors
        {
            // F: will be 1 sector bigger than G:
            fsize = (nExtendSectors + 1) >> 1;
        } else {
            fsize = nExtendSectors >> 1;
        }
        sprintf(buffer, "%s", "Confirm format:\n\2F:, G: Split evenly?");
        break;

    case F137_G:
        // F = LBASIZE_137GB and G takes the rest (legacy)
        fsize = LBASIZE_137GB;
        sprintf(buffer, "%s", "Confirm format:\n\2F: = 120GB, G: takes the rest?");
        break;
    case F_NOG:
        // F takes all
        fsize = nExtendSectors;
        sprintf(buffer, "%s", "Confirm format:\n\2F: take all, no G:?");
        break;
    default:
        return;
        break;
    }

    gstart = SECTOR_EXTEND + fsize;
    gsize  = nExtendSectors - fsize;


    if (ConfirmDialog(buffer, 1) == false) {
        UiHeader("Format F: drive");
        FATXFormatExtendedDrive(nDriveIndex, 5, SECTOR_EXTEND, fsize); // F: drive is partition 5 in table
        UIFooter();

        if (formatOption != F_NOG) {
            UiHeader("Format G: drive");
            FATXFormatExtendedDrive(nDriveIndex, 6, gstart, gsize); // G: drive is partition 6 in table
            UIFooter();
        } else // Print G drive entry in partition table being inactive and of null size.
        {
            if (tsaHarddiskInfo[nDriveIndex].m_fHasPartitionTable == 1) // No need to do anything if no MBR is on disk.
            {
                if (BootIdeReadSector(nDriveIndex, &buffer[0], 0x00, 0, 512)) {
                    VIDEO_ATTR = 0xffff0000;
                    printk("\n\1                Unable to read MBR sector...\n");
                    UIFooter();
                    return;
                } else {
                    mbr->TableEntries[6].Flags         = 0;
                    mbr->TableEntries[6].LBAStart      = SECTOR_EXTEND;
                    mbr->TableEntries[6].LBAStart_high = 0;
                    mbr->TableEntries[6].LBASize       = 0;
                    mbr->TableEntries[6].LBASize_high  = 0;
                    FATXSetMBR(nDriveIndex, mbr);
                }
            }
        }
    }
}

void AssertSMARTEnableDisable(void *customString) {
    LockUnlockCommonParams *tempItemPtr = (LockUnlockCommonParams *)customString;
    unsigned char           nIndexDrive = tempItemPtr->driveIndex;

    if (tsaHarddiskInfo[nIndexDrive].m_fSMARTEnabled) // Drive is already locked
    {
        driveToggleSMARTFeature(nIndexDrive, 0xD9); // 0xD9 is subcommand for disabling SMART.
    } else {
        driveToggleSMARTFeature(nIndexDrive, 0xD8); // 0xD8 is subcommand for enabling SMART.
    }
    if (tsaHarddiskInfo[nIndexDrive].m_fSMARTEnabled) {
        sprintf(tempItemPtr->string1, "%s", "Disable");
    } else {
        sprintf(tempItemPtr->string1, "%s", "Enable");
    }
}

void CheckSMARTRETURNSTATUS(void *customString) {
    unsigned char nIndexDrive = ((LockUnlockCommonParams *)customString)->driveIndex;
    int           pollReturn;

    UiHeader("Read S.M.A.R.T. status");

    VIDEO_ATTR = 0xffffffff;

    if (tsaHarddiskInfo[nIndexDrive].m_fSMARTEnabled) {
        pollReturn = driveSMARTRETURNSTATUS(nIndexDrive);
        printk("\n\n\n\1          S.M.A.R.T. return ");

        if (pollReturn == 0) {
            printk("drive is fine!");
        } else if (pollReturn == 1) {
            printk("drive exceeded threshold!\n\1           Please test drive!");
        } else {
            printk("unknown S.M.A.R.T. status...");
        }
    } else {
        printk("\n\1          S.M.A.R.T. not enabled.\n\1          Please enable S.M.A.R.T. to use this feature.");
    }

    UIFooter();
}

#define SMART_ATTRIBUTE_COUNT 30

typedef struct {
    unsigned char id; // 0 if not used
    uint16_t      flags;
    unsigned char value;
    unsigned char worst;
    unsigned char raw[6];
    unsigned char reserved;
} __attribute__((packed)) SMARTAttribute;

typedef struct {
    unsigned char id;
    unsigned char threshold;
    unsigned char reserved[10];
} __attribute__((packed)) SMARTThreshold;

// Not standard, but these mean the same on most drives.
static const char        *getSMARTAttributeName(const unsigned char id) {
    static const struct {
        unsigned char id;
        const char   *name;
    } names[] = {
        {0x01,           "Read errors"},
        {0x02,            "Throughput"},
        {0x03,          "Spin up time"},
        {0x04,      "Start/stop count"},
        {0x05,   "Reallocated sectors"},
        {0x07,           "Seek errors"},
        {0x08,      "Seek performance"},
        {0x09,         "Power on time"},
        {0x0A,       "Spin up retries"},
        {0x0B,   "Calibration retries"},
        {0x0C,          "Power cycles"},
        {0xB7,  "Interface downshifts"},
        {0xB8,     "End to end errors"},
        {0xBB,  "Uncorrectable errors"},
        {0xBC,      "Command timeouts"},
        {0xBD,       "High fly writes"},
        {0xBE,   "Airflow temperature"},
        {0xBF,          "Shock errors"},
        {0xC0,    "Power off retracts"},
        {0xC1,           "Load cycles"},
        {0xC2,           "Temperature"},
        {0xC3,         "ECC corrected"},
        {0xC4,   "Reallocation events"},
        {0xC5,       "Pending sectors"},
        {0xC6, "Offline uncorrectable"},
        {0xC7,    "Cable (CRC) errors"},
        {0xC8,          "Write errors"},
        {0xE7,         "SSD life left"},
        {0xE9,              "SSD wear"},
        {0xF0,      "Head flying time"},
        {0xF1,         "Total written"},
        {0xF2,            "Total read"},
    };

    for (int i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        if (names[i].id == id) {
            return names[i].name;
        }
    }
    return "Unknown";
}

static void printSMARTRawValue(char *text, const SMARTAttribute *attribute) {
    const unsigned int low  = attribute->raw[0] | (attribute->raw[1] << 8) | (attribute->raw[2] << 16) | ((unsigned int)attribute->raw[3] << 24);
    const unsigned int high = attribute->raw[4] | (attribute->raw[5] << 8);

    if (attribute->id == 0xC2 || attribute->id == 0xBE) {
        sprintf(text, "%u C", attribute->raw[0]); // The other bytes can be the lowest and highest temperatures
    } else if (high != 0) {
        sprintf(text, "0x%04X%08X", high, low); // Several values packed together
    } else {
        sprintf(text, "%u", low);
    }
}

#define SMART_TABLE_WIDTH 470

static const TEXTMENUCOLUMN smartColumns[] = {
    {                0, false}, // ID
    {               26, false}, // Attribute
    {              250,  true}, // Value
    {              300,  true}, // Worst
    {              350,  true}, // Limit
    {SMART_TABLE_WIDTH,  true}, // Raw
};

void ReadSMARTValues(void *customString) {
    const unsigned char   nIndexDrive = ((LockUnlockCommonParams *)customString)->driveIndex;
    unsigned char         values[512], thresholds[512];
    const SMARTAttribute *attributes = (const SMARTAttribute *)&values[2]; // After the version number
    const SMARTThreshold *limits     = (const SMARTThreshold *)&thresholds[2];
    TEXTMENU             *menuPtr;
    TEXTMENUITEM         *itemPtr;

    if (tsaHarddiskInfo[nIndexDrive].m_fSMARTEnabled == false || driveSMARTReadData(nIndexDrive, 0xD0, values) == false) {
        UiHeader("Read S.M.A.R.T. values");
        VIDEO_ATTR = 0xffffffff;
        if (tsaHarddiskInfo[nIndexDrive].m_fSMARTEnabled) {
            printk("\n           Unable to read S.M.A.R.T. values.");
        } else {
            printk("\n           S.M.A.R.T. not enabled.\n           Please enable S.M.A.R.T. to use this feature.");
        }
        UIFooter();
        return;
    }

    // Not every drive has them.
    if (driveSMARTReadData(nIndexDrive, 0xD1, thresholds) == false) {
        memset(thresholds, 0, sizeof(thresholds));
    }

    menuPtr = newTextMenu("");
    sprintf(menuPtr->szCaption, "S.M.A.R.T. values : %s", nIndexDrive ? "Slave" : "Master");
    menuPtr->smallChars   = true;
    menuPtr->visibleCount = 20;
    menuPtr->columns      = smartColumns;
    menuPtr->columnCount  = sizeof(smartColumns) / sizeof(smartColumns[0]);
    menuPtr->tableWidth   = SMART_TABLE_WIDTH;
    menuPtr->columnTitles = "ID\tAttribute\tValue\tWorst\tLimit\tRaw";

    for (int i = 0; i < SMART_ATTRIBUTE_COUNT; i++) {
        unsigned char threshold = 0;
        char          raw[20];

        if (attributes[i].id == 0) {
            continue;
        }

        // Most of the time they are in the same order, but that's not guaranteed.
        for (int j = 0; j < SMART_ATTRIBUTE_COUNT; j++) {
            if (limits[j].id == attributes[i].id) {
                threshold = limits[j].threshold;
                break;
            }
        }

        printSMARTRawValue(raw, &attributes[i]);
        itemPtr = addMenuItem(menuPtr, "", NULL, NULL);
        sprintf(itemPtr->szCaption, "%02X\t%s", attributes[i].id, getSMARTAttributeName(attributes[i].id));
        sprintf(itemPtr->szParameter, "\t%u\t%u\t%u\t%s", attributes[i].value, attributes[i].worst, threshold, raw);
        itemPtr->isWarning = threshold != 0 && attributes[i].value <= threshold;
    }

    if (menuPtr->firstMenuItem == NULL) {
        addMenuItem(menuPtr, "No values.", NULL, NULL);
    }

    ResetDrawChildTextMenu(menuPtr);
}
