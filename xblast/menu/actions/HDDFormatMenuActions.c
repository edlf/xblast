// SPDX-License-Identifier: GPL-2.0-or-later

#include "HDDFormatMenuActions.h"
#include "BootFATX.h"
#include "BootIde.h"
#include "BootVideo.h"
#include "MenuActions.h"
#include "TextMenu.h"
#include "lib/cromwell/cromString.h"
#include "statusMessages.h"
#include "stdlib.h"
#include "string.h"
#include "video.h"
#include "xblast/menu/misc/ConfirmDialog.h"

// In the partition table
#define PARTITION_F FATX_FIRST_EXTENDED_PARTITION
#define PARTITION_G (FATX_FIRST_EXTENDED_PARTITION + 1)

bool partitionsReplaced = false;

void FormatCacheDrives(void* drive) {
    const uint8_t driveId = *(uint8_t*)drive;

    if (ConfirmDialog("Confirm format cache drives?")) {
        UiHeader("Format cache drives");
        FATXFormatCacheDrives(driveId, true);
        UIFooter();
    }
}

void FormatDriveC(void* drive) {
    const uint8_t driveId = *(uint8_t*)drive;

    if (ConfirmDialog("Confirm format C: drive?")) {
        UiHeader("Format C: drive");
        FATXFormatDriveC(driveId, true);
        UIFooter();
    }
}

void FormatDriveE(void* drive) {
    const uint8_t driveId = *(uint8_t*)drive;

    if (ConfirmDialog("Confirm format E: drive?")) {
        UiHeader("Format E: drive");
        FATXFormatDriveE(driveId, true);
        UIFooter();
    }
}

// Sectors for F: and G:
static uint64_t getExtendedSize(uint8_t driveId) {
    const uint64_t size = FATXGetUsableEnd(driveId) - SECTOR_EXTEND;

    return size > LBA_MAX_SIZE ? LBA_MAX_SIZE : size;
}

// G: gets the sectors that F: doesn't use. If there are none, there's only F:.
static void formatExtendedDrives(uint8_t driveId, uint64_t sizeF, char* question) {
    const uint64_t startG = SECTOR_EXTEND + sizeF;
    const uint64_t sizeG  = getExtendedSize(driveId) - sizeF;

    if (ConfirmDialog(question) == false) {
        return;
    }

    partitionsReplaced = true;
    UiHeader("Format F: drive");
    FATXFormatExtendedDrive(driveId, PARTITION_F, SECTOR_EXTEND, sizeF);
    UIFooter();

    if (sizeG != 0) {
        UiHeader("Format G: drive");
        FATXFormatExtendedDrive(driveId, PARTITION_G, startG, sizeG);
        UIFooter();
    }
}

void FormatOnlyF(void* drive) {
    const uint8_t driveId = *(uint8_t*)drive;

    formatExtendedDrives(driveId, getExtendedSize(driveId), "Confirm format:\n\2F: take all, no G:?");
}

void FormatEqualFAndG(void* drive) {
    const uint8_t  driveId = *(uint8_t*)drive;
    const uint64_t half    = getExtendedSize(driveId) / 2;

    // Both start on a 4KB boundary
    formatExtendedDrives(driveId, half & ~(uint64_t)(SECTORS_PER_4KB - 1), "Confirm format:\n\2F:, G: Split evenly?");
}

void Format120GBFAndG(void* drive) {
    formatExtendedDrives(*(uint8_t*)drive, LBASIZE_137GB, "Confirm format:\n\2F: = 120GB, G: takes the rest?");
}

void FormatExtendedDrive(void* driveAndPartition) {
    const uint8_t driveId   = (*(uint8_t*)driveAndPartition) & 0x0f;
    const uint8_t partition = (*(uint8_t*)driveAndPartition) >> 4;
    char          text[40];

    sprintf(text, "Confirm format %c: drive?", FATXGetExtendedLetter(partition));
    if (ConfirmDialog(text)) {
        sprintf(text, "Format %c: drive", FATXGetExtendedLetter(partition));
        UiHeader(text);
        FATXFormatExistingDrive(driveId, partition);
        UIFooter();
    }
}

// What's in a partition, for the user to recognize it
static char* addPartitionLine(char* text, uint8_t driveId, const XboxPartitionTable* table, int partition) {
    const XboxPartitionTableEntry* entry = &table->TableEntries[partition];
    const uint64_t                 size  = FATXGetEntrySize(entry);
    DirEntry*                      files;
    FATXPartition*                 fatx;
    int                            count = -1;

    text += sprintf(text, "\n\2%c: ", FATXGetExtendedLetter(partition));
    if (FATXIsExtendedPartition(driveId, table, partition) == false) {
        return text + sprintf(text, "not found");
    }

    text += sprintf(text, "%uMB, ", (uint32_t)(size / 2048));
    fatx  = OpenFATXPartition(driveId, FATXGetEntryStart(entry), size * 512);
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

void WritePartitionTable(void* drive) {
    const uint8_t      driveId = *(uint8_t*)drive;
    XboxPartitionTable table;
    char               text[512], *end = text;
    const bool         isRead = FATXFindTable(driveId, &table);

    end += sprintf(end, "Write this partition table?\n\2Nothing is formatted.");
    for (int i = FATX_FIRST_EXTENDED_PARTITION; i < XboxPartitionTableEntryCount && isRead; i++) {
        if (i < FATX_FIRST_EXTENDED_PARTITION + 2 || FATXIsExtendedPartition(driveId, &table, i)) { // Always F: and G:
            end = addPartitionLine(end, driveId, &table, i);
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
        if (FATXSetMBR(driveId, &table)) {
            cromwellSuccess();
            partitionsReplaced = true;
            breakOutOfMenu     = 1; // HDDFormatMenuDynamic opens a new menu
        }
    }
    UIFooter();
}
