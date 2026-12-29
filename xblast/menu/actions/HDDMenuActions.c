// SPDX-License-Identifier: GPL-2.0-or-later

#include "HDDMenuActions.h"
#include "BootEEPROM.h"
#include "BootFATX.h"
#include "BootIde.h"
#include "BootVideo.h"
#include "FlashMenuActions.h"
#include "MenuActions.h"
#include "TextMenu.h"
#include "WebServerOps.h"
#include "lib/cromwell/cromString.h"
#include "lib/time/timeManagement.h"
#include "statusMessages.h"
#include "stdlib.h"
#include "string.h"
#include "video.h"
#include "xblast/menu/misc/ConfirmDialog.h"

static bool masterPasswordUnlockSequence(int nIndexDrive);

void        AssertLockUnlock(void* customStructPtr) {
    LockUnlockCommonParams* tempItemPtr = (LockUnlockCommonParams*)customStructPtr;
    uint8_t                 nIndexDrive = tempItemPtr->driveIndex;

    if ((tsaHarddiskInfo[nIndexDrive].m_securitySettings & 0x0002) == 0x0002) // Drive is already locked
    {
        UnlockHDD(nIndexDrive, 1, (uint8_t*)&eeprom, true); // 1 is for verbose
    } else {
        LockHDD(nIndexDrive, 1, (uint8_t*)&eeprom); // 1 is for verbose
    }

    if ((tsaHarddiskInfo[nIndexDrive].m_securitySettings & 0x0002) == 0x0002) {
        strcpy(tempItemPtr->string1, "Unl");
        strcpy(tempItemPtr->string2, "Unl");

    } else {
        strcpy(tempItemPtr->string1, "L");
        strcpy(tempItemPtr->string2, "L");
    }
}

void AssertLockUnlockFromNetwork(void* customStructPtr) {
    LockUnlockCommonParams* tempItemPtr = (LockUnlockCommonParams*)customStructPtr;
    uint8_t                 nIndexDrive = tempItemPtr->driveIndex;
    WebServerOps            temp        = WebServerOps_HDD1Lock;

    if (nIndexDrive == 0) {
        temp = WebServerOps_HDD0Lock;
    }

    enableNetflash((void*)&temp);

    if ((tsaHarddiskInfo[nIndexDrive].m_securitySettings & 0x0002) == 0x0002) {
        strcpy(tempItemPtr->string1, "Unl");
        strcpy(tempItemPtr->string2, "Unl");

    } else {
        strcpy(tempItemPtr->string1, "L");
        strcpy(tempItemPtr->string2, "L");
    }
}

static void printPassword(const uint8_t password[20]) {
    VIDEO_ATTR = COLOR_YELLOW;
    for (int i = 0; i < 20; i += 5) {
        centerScreenPrintk(VIDEO_CURSOR_POSY, "\2%02x %02x %02x %02x %02x\n", password[i], password[i + 1], password[i + 2], password[i + 3], password[i + 4]);
    }
}

static bool lockDrive(int nIndexDrive, bool verbose, uint8_t* eepromPtr) {
    uint8_t  password[20];
    uint32_t uIoBase = tsaHarddiskInfo[nIndexDrive].m_fwPortBase;

    if (eepromPtr == NULL) {
        printk("\n\n\n\n\n");
        goto endExec;
    }

    if (CalculateDrivePassword(nIndexDrive, password, eepromPtr)) {
        printk("Unable to calculate drive password - eeprom corrupt?");
        UIFooter();
        return false;
    }

    if (verbose) {
        centerScreenPrintk(VIDEO_CURSOR_POSY, "\n\n\nXBlast OS locks drives with a master password of\n\n\"\2TEAMASSEMBLY\2\"\n\n"
                                              "Please remember this as it could save your drive!\n\n"
                                              "The normal password (user password) the drive is\nbeing locked with is as follows:\n\n");
        printPassword(password);

        VIDEO_ATTR = COLOR_WHITE;
        centerScreenPrintk(VIDEO_CURSOR_POSY, "\nLocking drive");
        dots();
    }

    if (DriveSecurityChange(uIoBase, nIndexDrive, IDE_CMD_SECURITY_SET_PASSWORD, password)) {
    endExec:
        centerScreenPrintk(VIDEO_CURSOR_POSY, "\nLocking drive failed");
        cromwellError();
        UIFooter();
        return false;
    }

    if (verbose) {
        centerScreenPrintk(VIDEO_CURSOR_POSY, "\nMake a note of the password above.");
        UIFooter();
    }

    return true;
}

bool LockHDD(int nIndexDrive, bool verbose, uint8_t* eepromPtr) {
    if (verbose == false || ConfirmDialog("Confirm Lock HDD?")) {
        return lockDrive(nIndexDrive, verbose, eepromPtr);
    }
    return false;
}

static int unlockDrive(int nIndexDrive, bool verbose, uint8_t* eepromPtr, bool internalEEPROM) {
    uint8_t userPassword[21];
    int     result = -1; // Start assuming not good.
    int     i;

    if (eepromPtr == NULL) {
        printk("\n\n\n\n\nSecurity disable failed. No EEPROM data supplied!");
        goto endExec;
    }

    memset(userPassword, 0, sizeof(userPassword));
    if (CalculateDrivePassword(nIndexDrive, userPassword, eepromPtr)) {
        printk("\n\n\n\n\nUnable to calculate drive password - eeprom corrupt?");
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
            printk("\n\nSomething's wrong with the drive!\nJumping to Master Password Unlock sequence.");

            if (masterPasswordUnlockSequence(nIndexDrive)) {
                result  = 0; // Sucess
                verbose = true;
            } else {
                result = -1;
            }

            goto endExec;
        } else {
            if (HDD_SECURITY_SendATACommand(nIndexDrive, IDE_CMD_SECURITY_UNLOCK, (char*)userPassword, false)) {
                printk("\n\nUnlock drive failed. Supplied EEPROM is not good!");
                result = -1;

                goto endExec;
            }
        }
    }


    if (HDD_SECURITY_SendATACommand(nIndexDrive, IDE_CMD_SECURITY_DISABLE, (char*)userPassword, false)) {
        printk("\n\nUnlock drive failed.");
        printk("\nPassword used was:");

        for (i = 0; i < 20; i++) {
            printk(" %02X", userPassword[i]);
        }
        result = -1;

        goto endExec;
    } else {
        result = 0;
    }

    if (result == 0) {
        // It can be read now
        if (FATXCheckBRFR(nIndexDrive)) {
            tsaHarddiskInfo[nIndexDrive].m_fHasPartitionTable = FATXCheckMBR(nIndexDrive);
        }
        if (verbose) {
            centerScreenPrintk(VIDEO_CURSOR_POSY, "\n\n\nThis drive is now unlocked.");
        }
    }

endExec:
    if (verbose) {
        UIFooter();
    }

    return result;
}

// Returns 0 if it worked
int UnlockHDD(int nIndexDrive, bool verbose, uint8_t* eepromPtr, bool internalEEPROM) {
    if (tsaHarddiskInfo[nIndexDrive].m_securitySettings & 0x0010) // Unlock attempt counter expired
    {
        centerScreenPrintk(VIDEO_CURSOR_POSY, "\n\n\n\n\n\2Drive is now locked out.\n\2Reboot system to reset\n\2HDD unlock capabilities.");
        UIFooter();
        return -1;
    }

    if (verbose == false || ConfirmDialog("Confirm Unlock HDD?")) {
        return unlockDrive(nIndexDrive, verbose, eepromPtr, internalEEPROM);
    }
    return -1;
}

static bool masterPasswordUnlockSequence(int nIndexDrive) {
    uint8_t     i;
    const char* MasterPasswordList[] =
        {
            "TEAMASSEMBLY",
            "XBOXSCENE",
            "Seagate                         ",
            "WDCWDCWDCWDCWDCWDCWDCWDCWDCWDCW" // WDCWDCWDCWDCWDCWDCWDCWDCWDCWDCWD might also be valid. From personal experience WDCWDCWDCWDCWDCWDCWDCWDCWDCWDCW is more common.
        };
    printk("\nTrying Master Password unlock.");

    for (i = 0; i < 4; i++) {
        if ((tsaHarddiskInfo[nIndexDrive].m_securitySettings & 0x0010) == false) // Drive is not locked out.
        {
            if (HDD_SECURITY_SendATACommand(nIndexDrive, IDE_CMD_SECURITY_UNLOCK, (char*)MasterPasswordList[i], true)) {
                printk("\nMaster Password(%s) Unlock failed...", MasterPasswordList[i]);
            } else {
                HDD_SECURITY_SendATACommand(nIndexDrive, IDE_CMD_SECURITY_DISABLE, (char*)MasterPasswordList[i], true);
                printk("\nUnlock Using Master Password %s successful.\n", MasterPasswordList[i]);

                return true;
            }
        } else {
            printk("\nDrive is locked out. No further unlock attempts possible.\nPower cycle console to reset HDD state.\n");
            break;
        }
    }

    printk("\nMaster Password Unlock failed.\nNo suitable password found.\n");
    return false;
}


void DisplayHDDPassword(void* customString) {
    uint8_t nIndexDrive = ((LockUnlockCommonParams*)customString)->driveIndex;
    uint8_t password[20];

    UiHeader(nIndexDrive ? "HDD password : Slave" : "HDD password : Master");
    VIDEO_ATTR = COLOR_WHITE;

    if (CalculateDrivePassword(nIndexDrive, password, (uint8_t*)&eeprom)) {
        centerScreenPrintk(VIDEO_CURSOR_POSY, "\nUnable to calculate drive password - eeprom corrupt?");
    } else {
        centerScreenPrintk(VIDEO_CURSOR_POSY, "\nThe normal password (user password) for this\nXbox/Drive combination is as follows:\n\n");
        printPassword(password);
    }
    UIFooter();
}

void FormatCacheDrives(void* driveId) {
    uint8_t nIndexDrive = *(uint8_t*)driveId;

    if (ConfirmDialog("Confirm format cache drives?")) {
        UiHeader("Format cache drives");
        FATXFormatCacheDrives(nIndexDrive, 1); //'1' for verbose
        UIFooter();
    }
}

void FormatDriveC(void* driveId) {
    uint8_t nIndexDrive = *(uint8_t*)driveId;

    if (ConfirmDialog("Confirm format C: drive?")) {
        UiHeader("Format C: drive"); //'1' for verbose
        FATXFormatDriveC(nIndexDrive, 1);
        UIFooter();
    }
}

void FormatDriveE(void* driveId) {
    uint8_t nIndexDrive = *(uint8_t*)driveId;

    if (ConfirmDialog("Confirm format E: drive?")) {
        UiHeader("Format E: drive"); //'1' for verbose
        FATXFormatDriveE(nIndexDrive, 1);
        UIFooter();
    }
}

void DisplayHDDInfo(void* driveId) {
    const uint8_t nIndexDrive = *(uint8_t*)driveId;
    char          text[512], *end = text;

    end += sprintf(end, "\nModel : %s", tsaHarddiskInfo[nIndexDrive].m_szIdentityModelNumber);
    end += sprintf(end, "\nSerial : %s", tsaHarddiskInfo[nIndexDrive].m_szSerial);
    end += sprintf(end, "\nFirmware : %s", tsaHarddiskInfo[nIndexDrive].m_szFirmware);
    end += sprintf(end, "\nCapacity : %uGB", (uint32_t)(tsaHarddiskInfo[nIndexDrive].m_dwCountSectorsTotal / (2 * 1024 * 1024))); // In GB
    end += sprintf(end, "\nSectors : %u ", (uint32_t)tsaHarddiskInfo[nIndexDrive].m_dwCountSectorsTotal);
    end += sprintf(end, "\nSector size : %u logical, %u physical", tsaHarddiskInfo[nIndexDrive].m_dwLogicalSectorSize, tsaHarddiskInfo[nIndexDrive].m_dwPhysicalSectorSize);
    if (tsaHarddiskInfo[nIndexDrive].m_bCableConductors != 0) {
        end += sprintf(end, "\n# conductors : %u ", tsaHarddiskInfo[nIndexDrive].m_bCableConductors);
    } else {
        end += sprintf(end, "\n# conductors : Unknown");
    }
    end += sprintf(end, "\nType : %s", tsaHarddiskInfo[nIndexDrive].m_fSATA ? "SATA" : "IDE");
    end += sprintf(end, "\nLock Status : %s ", ((tsaHarddiskInfo[nIndexDrive].m_securitySettings & 0x0002) == 0x0002) ? "Locked" : "Unlocked");

    UiHeader(nIndexDrive ? "HDD info : Slave" : "HDD info : Master");
    VIDEO_ATTR = COLOR_WHITE;
    printCenteredBlock(text);
    UIFooter();
}

static const char* getColoredYesNo(bool isYes) {
    return isYes ? TEXT_GREEN "Yes" TEXT_WHITE : TEXT_RED "No" TEXT_WHITE;
}

// Of the table with the clusters in use, before anything else is done
#define COUNT_LENGTH 32768

typedef struct {
    const XboxPartitionTableEntry* entry;
    FATXPartition*                 fatx; // NULL if its free space isn't being counted, or not anymore
    uint32_t                       line; // On the page
} ShownPartition;

typedef struct {
    ShownPartition partitions[XboxPartitionTableEntryCount];
    int            count;
    uint32_t       top, left; // Of the first line
} PartitionPage;

static uint64_t getPartitionSize(const XboxPartitionTableEntry* entry) {
    return ((uint64_t)entry->LBASize_high << 32) | entry->LBASize;
}

static int addPartitionDetails(char* text, const XboxPartitionTableEntry* entry, const char* freeSpace) {
    const uint64_t size     = getPartitionSize(entry);
    const bool     isActive = entry->Flags == PE_PARTFLAGS_IN_USE;
    int            length   = sprintf(text, "    Active: %s    Size: %uMB", isActive ? "Yes" : "No", (uint32_t)(size / 2048));

    if (isActive) {
        length += sprintf(&text[length], "   Free: %s", freeSpace);
    }
    return length + sprintf(&text[length], "   Cluster: %uKB", CalculateClusterSize(size));
}

static FATXPartition* openListedPartition(uint8_t driveId, const XboxPartitionTableEntry* entry) {
    const uint64_t start = ((uint64_t)entry->LBAStart_high << 32) | entry->LBAStart;
    const uint64_t size  = getPartitionSize(entry);
    const uint64_t total = tsaHarddiskInfo[driveId].m_dwCountSectorsTotal;

    if (entry->Flags != PE_PARTFLAGS_IN_USE || size == 0 || start >= total || size > total - start) {
        return NULL;
    }
    return OpenFATXPartition(driveId, start, size * 512);
}

// Takes a while on big partitions, so it's done while the page is shown.
static void countFreeSpace(void* context) {
    PartitionPage* page = context;
    char           text[128], freeSpace[20];

    for (int i = 0; i < page->count; i++) {
        ShownPartition* partition = &page->partitions[i];
        const uint32_t  top       = page->top + partition->line * 16;
        uint64_t        size;
        int             result;

        if (partition->fatx == NULL) {
            continue;
        }
        result = FATXGetFreeSpace(partition->fatx, COUNT_LENGTH, &size);
        if (result == 0) {
            return;
        }
        CloseFATXPartition(partition->fatx);
        partition->fatx = NULL;

        sprintf(freeSpace, result == 1 ? "%uMB" : "?", (uint32_t)(size >> 20));
        addPartitionDetails(text, partition->entry, freeSpace);
        BootVideoClearScreen(top, top + 16);
        VIDEO_ATTR        = COLOR_WHITE;
        VIDEO_CURSOR_POSX = page->left;
        VIDEO_CURSOR_POSY = top;
        BootVideoChunkedPrint(text);
        return;
    }
}

void DisplayPartitionInfo(void* driveId) {
    const uint8_t      nIndexDrive = *(uint8_t*)driveId;
    XboxPartitionTable table;
    PartitionPage      page = {0};
    char               text[128 * (XboxPartitionTableEntryCount + 1)], *end = text;

    end += sprintf(end, "\nFATX Formatted? : %s", getColoredYesNo(tsaHarddiskInfo[nIndexDrive].m_enumDriveType == EDT_XBOXFS));
    end += sprintf(end, "\nXbox MBR on HDD? : %s", getColoredYesNo(tsaHarddiskInfo[nIndexDrive].m_fHasPartitionTable));
    end += sprintf(end, "\n");

    if (tsaHarddiskInfo[nIndexDrive].m_fHasPartitionTable == 0) {
        end += sprintf(end, "\nNo partition table to display.");
    } else if (FATXReadPartitionTable(nIndexDrive, &table) == false) {
        end += sprintf(end, "\nUnable to read the partition table...");
    } else {
        for (int i = 0; i < XboxPartitionTableEntryCount; i++) {
            const XboxPartitionTableEntry* entry = &table.TableEntries[i];

            if ((entry->Name[0] != ' ' || FATXIsExtendedPartition(nIndexDrive, &table, i)) && entry->LBAStart != 0) { // Valid partition entry only
                ShownPartition* partition = &page.partitions[page.count];
                char            name[sizeof(entry->Name) + 1];

                memcpy(name, entry->Name, sizeof(entry->Name)); // Not always terminated
                name[sizeof(entry->Name)] = '\0';
                if (name[0] == ' ') { // The ones after G: often don't have a name
                    sprintf(name, "Drive %c", FATXGetExtendedLetter(i));
                }

                partition->entry = entry;
                partition->fatx  = openListedPartition(nIndexDrive, entry);
                partition->line  = 5 + 2 * page.count; // After the ones above, and its name
                page.count++;

                end += sprintf(end, TEXT_ORANGE "\n%02d: %s" TEXT_WHITE "\n", i, name);
                end += addPartitionDetails(end, entry, partition->fatx != NULL ? "..." : "?");
            }
        }
    }

    UiHeader(nIndexDrive ? "Partition info : Slave" : "Partition info : Master");
    VIDEO_ATTR = COLOR_WHITE;
    page.top   = VIDEO_CURSOR_POSY;
    printCenteredBlock(text);
    page.left = vmode.xmargin + VIDEO_LEFT_MARGIN;
    UIFooterWithUpdates(countFreeSpace, &page);
    for (int i = 0; i < page.count; i++) {
        CloseFATXPartition(page.partitions[i].fatx);
    }
}

bool partitionsReplaced = false;

void FormatDriveFG(void* driveId) {
    const uint8_t nDriveIndex  = (*(uint8_t*)driveId) & 0x0f;
    const uint8_t formatOption = (*(uint8_t*)driveId) & 0xf0;
    uint64_t      fsize, gstart = SECTOR_EXTEND, gsize = 0;
    char          buffer[64];

    uint64_t      nExtendSectors = FATXGetUsableEnd(nDriveIndex) - SECTOR_EXTEND;

    // Clamp hdd size to the max of LBA48
    if (nExtendSectors > LBA_MAX_SIZE) {
        nExtendSectors = LBA_MAX_SIZE;
    }

    switch (formatOption) {
    case F_GEQUAL:
        // Split amount of sectors evenly on 2 partitions. Both start on a 4KB boundary.
        fsize = (nExtendSectors / 2) & ~(uint64_t)(SECTORS_PER_4KB - 1);
        strcpy(buffer, "Confirm format:\n\2F:, G: Split evenly?");
        break;

    case F137_G:
        // F = LBASIZE_137GB and G takes the rest (legacy)
        fsize = LBASIZE_137GB;
        strcpy(buffer, "Confirm format:\n\2F: = 120GB, G: takes the rest?");
        break;
    case F_NOG:
        // F takes all
        fsize = nExtendSectors;
        strcpy(buffer, "Confirm format:\n\2F: take all, no G:?");
        break;
    default:
        return;
        break;
    }

    gstart = SECTOR_EXTEND + fsize;
    gsize  = nExtendSectors - fsize;


    if (ConfirmDialog(buffer)) {
        partitionsReplaced = true;
        UiHeader("Format F: drive");
        FATXFormatExtendedDrive(nDriveIndex, 5, SECTOR_EXTEND, fsize); // F: drive is partition 5 in table
        UIFooter();

        if (formatOption != F_NOG) {
            UiHeader("Format G: drive");
            FATXFormatExtendedDrive(nDriveIndex, 6, gstart, gsize); // G: drive is partition 6 in table
            UIFooter();
        }
    }
}

void FormatExtendedDrive(void* driveId) {
    const uint8_t nDriveIndex = (*(uint8_t*)driveId) & 0x0f;
    const uint8_t partition   = (*(uint8_t*)driveId) >> 4;
    char          text[40];

    sprintf(text, "Confirm format %c: drive?", FATXGetExtendedLetter(partition));
    if (ConfirmDialog(text)) {
        sprintf(text, "Format %c: drive", FATXGetExtendedLetter(partition));
        UiHeader(text);
        FATXFormatExistingDrive(nDriveIndex, partition);
        UIFooter();
    }
}

// What's in a partition, for the user to recognize it
static char* addPartitionLine(char* text, uint8_t driveId, const XboxPartitionTable* table, int partition) {
    const XboxPartitionTableEntry* entry = &table->TableEntries[partition];
    const uint64_t                 start = ((uint64_t)entry->LBAStart_high << 32) | entry->LBAStart;
    const uint64_t                 size  = ((uint64_t)entry->LBASize_high << 32) | entry->LBASize;
    DirEntry*                      files;
    FATXPartition*                 fatx;
    int                            count = -1;

    text += sprintf(text, "\n\2%c: ", FATXGetExtendedLetter(partition));
    if (FATXIsExtendedPartition(driveId, table, partition) == false) {
        return text + sprintf(text, "not found");
    }

    text += sprintf(text, "%uMB, ", (uint32_t)(size / 2048));
    fatx  = OpenFATXPartition(driveId, start, size * 512);
    files = malloc(FATX_MAX_FILES_FOLDER * sizeof(DirEntry));
    if (fatx != NULL && files != NULL) {
        count = FATXReadDir(fatx, FATX_ROOT_FAT_CLUSTER, files, FATX_MAX_FILES_FOLDER);
    }
    free(files);
    CloseFATXPartition(fatx);
    if (count < 0) {
        return text + sprintf(text, "unreadable");
    }
    return text + (count == 0 ? sprintf(text, "empty") : sprintf(text, "%d item%s", count, count == 1 ? "" : "s"));
}

void WritePartitionTable(void* driveId) {
    const uint8_t      drive = *(uint8_t*)driveId;
    XboxPartitionTable table;
    char               text[512], *end = text;
    const bool         isRead = FATXFindTable(drive, &table);

    end += sprintf(end, "Write this partition table?\n\2Nothing is formatted.");
    for (int i = FATX_FIRST_EXTENDED_PARTITION; i < XboxPartitionTableEntryCount && isRead; i++) {
        if (i < FATX_FIRST_EXTENDED_PARTITION + 2 || FATXIsExtendedPartition(drive, &table, i)) { // Always F: and G:
            end = addPartitionLine(end, drive, &table, i);
        }
    }
    if (isRead && ConfirmDialog(text) == false) {
        return;
    }

    UiHeader("Write partition table");
    VIDEO_ATTR = COLOR_WHITE;
    if (isRead == false) {
        printk("\n\n\nUnable to read the drive, nothing was written.");
        cromwellWarning();
    } else {
        printk("\n\n\nWriting partition table.   ");
        if (FATXSetMBR(drive, &table)) {
            cromwellSuccess();
            partitionsReplaced = true;
            breakOutOfMenu     = 1; // HDDFormatMenuDynamic opens a new menu
        }
    }
    UIFooter();
}

void AssertSMARTEnableDisable(void* customString) {
    LockUnlockCommonParams* tempItemPtr = (LockUnlockCommonParams*)customString;
    uint8_t                 nIndexDrive = tempItemPtr->driveIndex;

    if (tsaHarddiskInfo[nIndexDrive].m_fSMARTEnabled) // Drive is already locked
    {
        driveToggleSMARTFeature(nIndexDrive, 0xD9); // 0xD9 is subcommand for disabling SMART.
    } else {
        driveToggleSMARTFeature(nIndexDrive, 0xD8); // 0xD8 is subcommand for enabling SMART.
    }
    if (tsaHarddiskInfo[nIndexDrive].m_fSMARTEnabled) {
        strcpy(tempItemPtr->string1, "Disable");
    } else {
        strcpy(tempItemPtr->string1, "Enable");
    }
}

static const char* getSMARTStatus(uint8_t nIndexDrive, uint32_t* color) {
    switch (driveSMARTRETURNSTATUS(nIndexDrive)) {
    case 0:
        *color = COLOR_GREEN;
        return "OK";
    case 1:
        *color = COLOR_LIGHT_RED;
        return "NOK";
    default:
        *color = COLOR_GRAY;
        return "Unknown";
    }
}

#define SMART_ATTRIBUTE_COUNT 30

typedef struct {
    uint8_t  id; // 0 if not used
    uint16_t flags;
    uint8_t  value;
    uint8_t  worst;
    uint8_t  raw[6];
    uint8_t  reserved;
} __attribute__((packed)) SMARTAttribute;

typedef struct {
    uint8_t id;
    uint8_t threshold;
    uint8_t reserved[10];
} __attribute__((packed)) SMARTThreshold;

// Not standard, but these mean the same on most drives.
static const char*        getSMARTAttributeName(const uint8_t id) {
    static const struct {
        uint8_t     id;
        const char* name;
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

static void printSMARTRawValue(char* text, const SMARTAttribute* attribute) {
    const uint32_t low  = attribute->raw[0] | (attribute->raw[1] << 8) | (attribute->raw[2] << 16) | ((uint32_t)attribute->raw[3] << 24);
    const uint32_t high = attribute->raw[4] | (attribute->raw[5] << 8);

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

void ReadSMARTValues(void* customString) {
    const uint8_t         nIndexDrive = ((LockUnlockCommonParams*)customString)->driveIndex;
    uint8_t               values[512], thresholds[512];
    const SMARTAttribute* attributes = (const SMARTAttribute*)&values[2]; // After the version number
    const SMARTThreshold* limits     = (const SMARTThreshold*)&thresholds[2];
    TEXTMENU*             menuPtr;
    TEXTMENUITEM*         itemPtr;
    const char*           status      = NULL;
    uint32_t              statusColor = COLOR_WHITE;

    if (tsaHarddiskInfo[nIndexDrive].m_fSMARTEnabled) {
        status = getSMARTStatus(nIndexDrive, &statusColor);
    }

    if (status == NULL || driveSMARTReadData(nIndexDrive, 0xD0, values) == false) {
        UiHeader("Read S.M.A.R.T. values");
        VIDEO_ATTR = COLOR_WHITE;
        if (status != NULL) {
            printk("\n");
            centerScreenPrintTwoColors("Status: ", COLOR_WHITE, status, statusColor);
            VIDEO_ATTR = COLOR_WHITE;
            centerScreenPrintk(VIDEO_CURSOR_POSY, "Unable to read S.M.A.R.T. values.");
        } else {
            centerScreenPrintk(VIDEO_CURSOR_POSY, "\nS.M.A.R.T. not enabled.\nPlease enable S.M.A.R.T. to use this feature.");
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
    menuPtr->status       = status;
    menuPtr->statusColor  = statusColor;
    menuPtr->columns      = smartColumns;
    menuPtr->columnCount  = sizeof(smartColumns) / sizeof(smartColumns[0]);
    menuPtr->tableWidth   = SMART_TABLE_WIDTH;
    menuPtr->columnTitles = "ID\tAttribute\tValue\tWorst\tLimit\tRaw";

    for (int i = 0; i < SMART_ATTRIBUTE_COUNT; i++) {
        uint8_t threshold = 0;
        char    raw[20];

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
    useTableHeight(menuPtr);

    ResetDrawChildTextMenu(menuPtr);
}
