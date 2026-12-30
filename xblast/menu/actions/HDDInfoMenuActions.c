// SPDX-License-Identifier: GPL-2.0-or-later

#include "HDDInfoMenuActions.h"
#include "BootFATX.h"
#include "BootIde.h"
#include "BootVideo.h"
#include "MenuActions.h"
#include "lib/cromwell/cromString.h"
#include "string.h"
#include "video.h"

const char* getDriveName(uint8_t driveId) {
    return driveId == 0 ? "Master" : "Slave";
}

void showDriveHeader(const char* title, uint8_t driveId) {
    char text[40];

    sprintf(text, "%s : %s", title, getDriveName(driveId));
    UiHeader(text);
}

void DisplayHDDInfo(void* drive) {
    const uint8_t    driveId = *(uint8_t*)drive;
    const DriveInfo* info    = &driveInfo[driveId];
    char             text[512], *end = text;

    end += sprintf(end, "\nModel : %s", info->model);
    end += sprintf(end, "\nSerial : %s", info->serial);
    end += sprintf(end, "\nFirmware : %s", info->firmware);
    end += sprintf(end, "\nCapacity : %uGB", (uint32_t)(info->sectorCount / (2 * 1024 * 1024))); // In GB
    end += sprintf(end, "\nSectors : %u ", (uint32_t)info->sectorCount);
    end += sprintf(end, "\nSector size : %u logical, %u physical", info->logicalSectorSize, info->physicalSectorSize);
    if (info->cableConductors != 0) {
        end += sprintf(end, "\n# conductors : %u ", info->cableConductors);
        if (info->cableConductors == 40) {
            end += sprintf(end, "(not certain)"); // Drives that can't detect it say that too
        }
    } else {
        end += sprintf(end, "\n# conductors : Unknown");
    }
    end += sprintf(end, "\nType : %s", info->isSATA ? "SATA" : "IDE");
    end += sprintf(end, "\nLock Status : %s ", hasDrivePassword(driveId) ? "Locked" : "Unlocked");

    showDriveHeader("HDD info", driveId);
    VIDEO_ATTR = COLOR_WHITE;
    printCenteredBlock(text);
    UIFooter();
}

static const char* getColoredYesNo(bool isYes) {
    return isYes ? TEXT_GREEN "Yes" TEXT_WHITE : TEXT_RED "No" TEXT_WHITE;
}

// Of the table with the clusters in use, before anything else is done
#define COUNT_LENGTH 524288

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

static int addPartitionDetails(char* text, const XboxPartitionTableEntry* entry, const char* freeSpace) {
    const uint64_t size     = FATXGetEntrySize(entry);
    const bool     isActive = entry->Flags == PE_PARTFLAGS_IN_USE;
    int            length   = sprintf(text, "    Active: %s    Size: %uMB", isActive ? "Yes" : "No", (uint32_t)(size / 2048));

    if (isActive) {
        length += sprintf(&text[length], "   Free: %s", freeSpace);
    }
    return length + sprintf(&text[length], "   Cluster: %uKB", CalculateClusterSize(size));
}

static FATXPartition* openListedPartition(uint8_t driveId, const XboxPartitionTableEntry* entry) {
    const uint64_t start = FATXGetEntryStart(entry);
    const uint64_t size  = FATXGetEntrySize(entry);
    const uint64_t total = driveInfo[driveId].sectorCount;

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

// The ones after G: often don't have a name
static bool isShown(uint8_t driveId, const XboxPartitionTable* table, int partition) {
    const XboxPartitionTableEntry* entry = &table->TableEntries[partition];

    return entry->LBAStart != 0 && (entry->Name[0] != ' ' || FATXIsExtendedPartition(driveId, table, partition));
}

static void getPartitionName(char* name, const XboxPartitionTableEntry* entry, int partition) {
    if (entry->Name[0] == ' ') {
        sprintf(name, "Drive %c", FATXGetExtendedLetter(partition));
    } else {
        memcpy(name, entry->Name, sizeof(entry->Name)); // Not always terminated
        name[sizeof(entry->Name)] = '\0';
    }
}

// Returns the length of what's added to the text
static int addPartition(PartitionPage* page, char* text, uint8_t driveId, const XboxPartitionTable* table, int partition) {
    const XboxPartitionTableEntry* entry = &table->TableEntries[partition];
    ShownPartition*                shown = &page->partitions[page->count];
    char                           name[sizeof(entry->Name) + 1];
    int                            length;

    shown->entry = entry;
    shown->fatx  = openListedPartition(driveId, entry);
    shown->line  = 5 + 2 * page->count; // After the ones above, and its name
    page->count++;

    getPartitionName(name, entry, partition);
    length = sprintf(text, TEXT_ORANGE "\n%02d: %s" TEXT_WHITE "\n", partition, name);
    return length + addPartitionDetails(&text[length], entry, shown->fatx != NULL ? "..." : "?");
}

void DisplayPartitionInfo(void* drive) {
    const uint8_t      driveId = *(uint8_t*)drive;
    const DriveInfo*   info    = &driveInfo[driveId];
    XboxPartitionTable table;
    PartitionPage      page = {0};
    char               text[128 * (XboxPartitionTableEntryCount + 1)], *end = text;

    end += sprintf(end, "\nFATX Formatted? : %s", getColoredYesNo(info->isFATX));
    end += sprintf(end, "\nXbox MBR on HDD? : %s", getColoredYesNo(info->hasPartitionTable));
    end += sprintf(end, "\n");

    if (info->hasPartitionTable == false) {
        end += sprintf(end, "\nNo partition table to display.");
    } else if (FATXReadPartitionTable(driveId, &table) == false) {
        end += sprintf(end, "\nUnable to read the partition table...");
    } else {
        for (int i = 0; i < XboxPartitionTableEntryCount; i++) {
            if (isShown(driveId, &table, i)) {
                end += addPartition(&page, end, driveId, &table, i);
            }
        }
    }

    showDriveHeader("Partition info", driveId);
    VIDEO_ATTR = COLOR_WHITE;
    page.top   = VIDEO_CURSOR_POSY;
    printCenteredBlock(text);
    page.left = vmode.xmargin + VIDEO_LEFT_MARGIN;
    UIFooterWithUpdates(countFreeSpace, &page);
    for (int i = 0; i < page.count; i++) {
        CloseFATXPartition(page.partitions[i].fatx);
    }
}
