/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "DumpFile.h"
#include "BootFAT.h"
#include "BootFATX.h"
#include "BootIde.h"
#include "MenuActions.h"
#include "USBDrives.h"
#include "boot.h"
#include "cromwell.h"
#include "stdlib.h"
#include "string.h"

#define DUMP_FOLDER     "XBlast"
#define DUMP_MAX_NUMBER 999

// What's being saved. The menu functions don't have room for it.
static struct {
    char                *folder;
    const char          *name;
    const unsigned char *data;
    unsigned int         size;
} dump;

static void setFilename(char *filename, const int number) {
    sprintf(filename, "%s_%d.bin", dump.name, number);
}

// These never replace an older dump, it can be the only copy of the original. filename receives the name that was used.

static bool writeToFATX(FATXPartition *partition, char *filename) {
    FATXFILEINFO fileinfo;
    int          folderCluster = FATXMakeDir(partition, FATX_ROOT_FAT_CLUSTER, DUMP_FOLDER);

    if (folderCluster != -1) {
        folderCluster = FATXMakeDir(partition, folderCluster, dump.folder);
    }
    if (folderCluster == -1) {
        return false;
    }

    for (int i = 1; i <= DUMP_MAX_NUMBER; i++) {
        setFilename(filename, i);
        if (FATXFindFile(partition, filename, folderCluster, &fileinfo) == false) {
            return FATXWriteFile(partition, folderCluster, filename, dump.data, dump.size);
        }
    }
    return false;
}

static bool writeToFAT(FATVolume *volume, char *filename) {
    DirEntry parent, folder, file;

    if (FATMakeDir(volume, &volume->root, DUMP_FOLDER, &parent) == false || FATMakeDir(volume, &parent, dump.folder, &folder) == false) {
        return false;
    }

    for (int i = 1; i <= DUMP_MAX_NUMBER; i++) {
        int found;

        setFilename(filename, i);
        found = FATFind(volume, &folder, filename, &file);
        if (found != 1) {
            return found == 0 && FATWriteFile(volume, &folder, filename, dump.data, dump.size);
        }
    }
    return false;
}

static void showResult(const bool isWritten, const char *drive, const char *filename) {
    if (isWritten) {
        UiHeader("Success.");
        printk("\n           Saved to \"%s\\" DUMP_FOLDER "\\%s\\%s\" (%u bytes).", drive, dump.folder, filename, dump.size);
    } else {
        UiHeader("Error!!!");
        printk("\n           Unable to write to \"%s\\" DUMP_FOLDER "\\%s\".\n           Is drive full or write protected?", drive, dump.folder);
    }
    UIFooter();
}

static void showOpenError(const char *drive) {
    UiHeader("Error!!!");
    printk("\n           Unable to open %s. Is drive formatted?", drive);
    UIFooter();
}

static void saveToHDD(void *ignored) {
    FATXPartition *partition = FATXOpenDrive(0, 'E');
    char           filename[FATX_FILENAME_MAX + 1];
    bool           isWritten;

    if (partition == NULL) {
        showOpenError("E:");
        return;
    }
    isWritten = writeToFATX(partition, filename);
    CloseFATXPartition(partition);
    showResult(isWritten, "E:", filename);
}

static void saveToUSB(void *data) {
    const unsigned int drive = *(const int *)data;
    FATXPartition     *partition;
    FATVolume         *volume;
    USB_STORAGE_INFO   info;
    char               filename[FATX_FILENAME_MAX + 1], driveName[8];
    bool               isOpen, isWritten = false;

    if (openUSBDrive(drive, "Save to USB drive", &info) == false) {
        return;
    }
    sprintf(driveName, "usb%u:", drive);

    partition = FATXOpenUSBDrive(drive, &info);
    if (partition != NULL) {
        isWritten = writeToFATX(partition, filename);
        CloseFATXPartition(partition);
        showResult(isWritten, driveName, filename);
        return;
    }

    volume = malloc(sizeof(FATVolume));
    isOpen = volume != NULL && FATOpenUSBDrive(drive, &info, volume);
    if (isOpen) {
        isWritten = writeToFAT(volume, filename);
    }
    free(volume);

    if (isOpen) {
        showResult(isWritten, driveName, filename);
    } else {
        showOpenError(driveName);
    }
}

void saveDump(char *folder, const char *name, const unsigned char *data, const unsigned int size) {
    const bool hasHDD  = tsaHarddiskInfo[0].m_fDriveExists && tsaHarddiskInfo[0].m_fAtapi == 0;
    TEXTMENU  *menuPtr = newTextMenu("Save to");

    dump.folder        = folder;
    dump.name          = name;
    dump.data          = data;
    dump.size          = size;

    if (hasHDD) {
        addMenuItem(menuPtr, "E:", saveToHDD, NULL);
    }
    addUSBDrives(menuPtr, saveToUSB);

    if (hasHDD && menuPtr->firstMenuItem->nextMenuItem == NULL) {
        freeTextMenuAllocMem(menuPtr);
        saveToHDD(NULL); // Nothing to choose from
        return;
    }
    if (menuPtr->firstMenuItem == NULL) {
        addMenuItem(menuPtr, "No drive connected", NULL, NULL);
    }
    ResetDrawChildTextMenu(menuPtr);
}
