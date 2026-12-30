// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _DRIVE_H_
#define _DRIVE_H_

// The same functions for all drives. See BootFATX.h and BootFAT.h for what they do.

#include "BootFAT.h"
#include "BootFATX.h"
#include "dirEntry.h"
#include "drivers/usb/sys/usbstorage.h"
#include "fileSource.h"
#include <stdbool.h>
#include <stdint.h>

// An open drive, FATX or FAT. Everything that uses the same drive has to share this, there's a cache in it.
typedef struct {
    FATXPartition* partition; // NULL if it isn't FATX, volume is used instead
    FATVolume*     volume;
    DirEntry       root; // Its name is the one of the drive
} Drive;

// A file that is written piece by piece
typedef struct {
    const Drive* drive; // NULL if it isn't used
    uint32_t     size, oldSize;
    FATXNewFile  fatx;
    FATNewFile   fat;
} NewFile;

bool driveIsOpen(const Drive* drive);
void driveSetPartition(Drive* drive, FATXPartition* partition, const char* name);                       // It can be NULL
bool driveOpenUSB(Drive* drive, const uint32_t number, const USB_STORAGE_INFO* info, const char* name); // After UsbStorageOpen()
void driveClose(Drive* drive);

int  driveGetFreeSpace(const Drive* drive, uint32_t maxLength, uint64_t* size); // Can take several calls
int  driveReadFolder(const Drive* drive, const DirEntry* folder, DirEntry* entries, int maxEntries);
int  driveFind(const Drive* drive, const DirEntry* folder, const char* name, DirEntry* result);
bool driveIsTooBig(const Drive* drive, const DirEntry* file); // 4GB or more, nothing can be done with those
bool driveReadNext(const Drive* drive, const DirEntry* file, FilePosition* position, uint8_t* buffer, uint32_t length);
bool driveSeek(const Drive* drive, const DirEntry* file, FilePosition* position, uint32_t offset);

bool driveMakeFolder(const Drive* drive, const DirEntry* parent, const char* name, DirEntry* result);
bool driveWriteFile(const Drive* drive, const DirEntry* folder, const char* name, const uint8_t* data, uint32_t size);
bool driveWriteFileFrom(const Drive* drive, const DirEntry* folder, const char* name, const FileSource* source, uint32_t size);
bool driveDelete(const Drive* drive, const DirEntry* folder, const DirEntry* file);
bool driveMove(const Drive* drive, const DirEntry* folder, const DirEntry* file, const DirEntry* newFolder, const char* newName);
bool driveSetDate(const Drive* drive, const DirEntry* folder, const DirEntry* file, uint16_t date, uint16_t time);

bool driveStartFile(const Drive* drive, const DirEntry* folder, const char* name, NewFile* file);
bool driveContinueFile(const Drive* drive, const DirEntry* folder, const DirEntry* existing, NewFile* file);
bool driveAppend(NewFile* file, const uint8_t* data, uint32_t length);
void driveSetFolder(NewFile* file, const DirEntry* folder); // After the folder it goes to was moved
bool driveFinishFile(NewFile* file);                        // Also cancels it if it fails
void driveCancelFile(NewFile* file);

#endif // _DRIVE_H_
