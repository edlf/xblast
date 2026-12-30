// SPDX-License-Identifier: GPL-2.0-or-later

#include "Drive.h"
#include "string.h"
#include <stdlib.h>

// Opening

bool driveIsOpen(const Drive* drive) {
    return drive->partition != NULL || drive->volume != NULL;
}

static void setRoot(Drive* drive, const char* name) {
    if (drive->volume != NULL) {
        drive->root = drive->volume->root;
    } else {
        memset(&drive->root, 0, sizeof(drive->root));
        drive->root.start = FATX_ROOT_FAT_CLUSTER;
    }
    drive->root.isDirectory = true;
    strcpy(drive->root.name, name);
}

void driveSetPartition(Drive* drive, FATXPartition* partition, const char* name) {
    drive->partition = partition;
    drive->volume    = NULL;
    setRoot(drive, name);
}

bool driveOpenUSB(Drive* drive, const uint32_t number, const USB_STORAGE_INFO* info, const char* name) {
    memset(drive, 0, sizeof(*drive));
    drive->partition = FATXOpenUSBDrive(number, info);
    if (drive->partition == NULL) {
        drive->volume = malloc(sizeof(FATVolume));
        if (drive->volume == NULL || FATOpenUSBDrive(number, info, drive->volume) == false) {
            driveClose(drive);
            return false;
        }
        drive->volume->showHidden = true; // Folders with hidden files aren't empty
    }
    setRoot(drive, name);
    return true;
}

void driveClose(Drive* drive) {
    CloseFATXPartition(drive->partition);
    free(drive->volume);
    memset(drive, 0, sizeof(*drive));
}

// Reading

int driveGetFreeSpace(const Drive* drive, uint32_t maxLength, uint64_t* size) {
    return drive->partition != NULL ? FATXGetFreeSpace(drive->partition, maxLength, size) : FATGetFreeSpace(drive->volume, maxLength, size);
}

int driveReadFolder(const Drive* drive, const DirEntry* folder, DirEntry* entries, int maxEntries) {
    return drive->partition != NULL ? FATXReadDir(drive->partition, folder->start, entries, maxEntries) : FATReadDir(drive->volume, folder, entries, maxEntries);
}

int driveFind(const Drive* drive, const DirEntry* folder, const char* name, DirEntry* result) {
    return drive->partition != NULL ? FATXFind(drive->partition, folder->start, name, result) : FATFind(drive->volume, folder, name, result);
}

bool driveIsTooBig(const Drive* drive, const DirEntry* file) {
    return drive->partition == NULL && file->size == 0xffffffff;
}

bool driveReadNext(const Drive* drive, const DirEntry* file, FilePosition* position, uint8_t* buffer, uint32_t length) {
    return drive->partition != NULL ? FATXReadNext(drive->partition, file, position, buffer, length) : FATReadNext(drive->volume, file, position, buffer, length);
}

bool driveSeek(const Drive* drive, const DirEntry* file, FilePosition* position, uint32_t offset) {
    return drive->partition != NULL ? FATXSeek(drive->partition, file, position, offset) : FATSeek(drive->volume, file, position, offset);
}

// Changing

bool driveMakeFolder(const Drive* drive, const DirEntry* parent, const char* name, DirEntry* result) {
    if (drive->partition == NULL) {
        return FATMakeDir(drive->volume, parent, name, result);
    }
    return FATXMakeDir(drive->partition, parent->start, name) != -1 && FATXFind(drive->partition, parent->start, name, result) == 1;
}

bool driveWriteFile(const Drive* drive, const DirEntry* folder, const char* name, const uint8_t* data, uint32_t size) {
    return drive->partition != NULL ? FATXWriteFile(drive->partition, folder->start, name, data, size) : FATWriteFile(drive->volume, folder, name, data, size);
}

bool driveWriteFileFrom(const Drive* drive, const DirEntry* folder, const char* name, const FileSource* source, uint32_t size) {
    return drive->partition != NULL ? FATXWriteFileFrom(drive->partition, folder->start, name, source, size)
                                    : FATWriteFileFrom(drive->volume, folder, name, source, size);
}

bool driveDelete(const Drive* drive, const DirEntry* folder, const DirEntry* file) {
    return drive->partition != NULL ? FATXDelete(drive->partition, folder->start, file) : FATDelete(drive->volume, folder, file);
}

bool driveMove(const Drive* drive, const DirEntry* folder, const DirEntry* file, const DirEntry* newFolder, const char* newName) {
    return drive->partition != NULL ? FATXMove(drive->partition, folder->start, file, newFolder->start, newName)
                                    : FATMove(drive->volume, folder, file, newFolder, newName);
}

bool driveSetDate(const Drive* drive, const DirEntry* folder, const DirEntry* file, uint16_t date, uint16_t time) {
    return drive->partition != NULL ? FATXSetDate(drive->partition, folder->start, file, date, time) : FATSetDate(drive->volume, folder, file, date, time);
}

// Writing piece by piece

bool driveStartFile(const Drive* drive, const DirEntry* folder, const char* name, NewFile* file) {
    const bool isStarted = drive->partition != NULL ? FATXStartFile(drive->partition, folder->start, name, &file->fatx)
                                                    : FATStartFile(drive->volume, folder, name, &file->fat);

    file->drive          = isStarted ? drive : NULL;
    file->size           = 0;
    file->oldSize        = 0;
    return isStarted;
}

bool driveContinueFile(const Drive* drive, const DirEntry* folder, const DirEntry* existing, NewFile* file) {
    const bool isStarted = drive->partition != NULL ? FATXContinueFile(drive->partition, folder->start, existing, &file->fatx)
                                                    : FATContinueFile(drive->volume, folder, existing, &file->fat);

    file->drive          = isStarted ? drive : NULL;
    file->size           = existing->size;
    file->oldSize        = existing->size;
    return isStarted;
}

bool driveAppend(NewFile* file, const uint8_t* data, uint32_t length) {
    file->size += length;
    return file->drive->partition != NULL ? FATXAppend(&file->fatx, data, length) : FATAppend(&file->fat, data, length);
}

void driveSetFolder(NewFile* file, const DirEntry* folder) {
    file->fat.folder = *folder; // On FATX, it only needs the first cluster. That one stays the same.
}

bool driveFinishFile(NewFile* file) {
    const bool isFinished = file->drive->partition != NULL ? FATXFinishFile(&file->fatx) : FATFinishFile(&file->fat);

    file->drive           = NULL;
    return isFinished;
}

void driveCancelFile(NewFile* file) {
    if (file->drive == NULL) {
        return; // Already done by driveFinishFile()
    }
    if (file->drive->partition != NULL) {
        FATXCancelFile(&file->fatx);
    } else {
        FATCancelFile(&file->fat);
    }
    file->drive = NULL;
}
