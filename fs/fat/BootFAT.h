// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _BootFAT_H_
#define _BootFAT_H_

// FAT12, FAT16, FAT32 and exFAT on USB drives, with long file names.

#include "dirEntry.h"
#include "drivers/usb/sys/usbstorage.h"
#include "fileSource.h"
#include <stdbool.h>
#include <stdint.h>

#define FAT_PART_SIZE      4096
#define FAT_WRITE_NAME_MAX 64 // Longest name that can be created
#define FAT_ENTRY_SIZE     32

// Something too big to be kept in memory. Only a part of it is.
typedef struct {
    uint64_t address; // In bytes, from the start of the drive
    uint32_t size;
    uint32_t copies; // One after the other. Only the first one is read.
    uint32_t copyDistance;
    uint32_t offset; // Of the part in memory
    bool     isChanged;
    uint8_t  part[FAT_PART_SIZE];
} FATTable;

typedef struct {
    uint32_t usbDrive;
    bool     isExFAT;
    bool     isReadOnly;
    bool     showHidden;   // List hidden files too, false once opened
    uint32_t entryBits;    // Size of a table entry: 12, 16 or 32
    uint32_t clusterSize;  // In bytes
    uint32_t clusterCount; // The first one is number 2
    DirEntry root;

    // In bytes, from the start of the drive
    uint64_t address;
    uint64_t infoAddress; // FAT32 only, 0 if there is none
    uint64_t rootAddress; // Only for FAT12 and FAT16, it's a folder like any other on the others
    uint64_t cluster2Address;
    uint32_t rootSize;

    uint32_t nextFree; // Where to start looking for free clusters
    FATTable table;    // Can be hundreds of MB on big drives
    FATTable bitmap;   // Clusters in use, only on exFAT. Its size is 0 until something is written.

    uint8_t  folderPart[FAT_PART_SIZE];
} FATVolume;

bool FATOpenUSBDrive(const uint32_t usbDrive, const USB_STORAGE_INFO* info, FATVolume* volume); // After UsbStorageOpen()
int  FATReadDir(FATVolume* volume, const DirEntry* folder, DirEntry* entries, int maxEntries);
bool FATReadFile(FATVolume* volume, const DirEntry* file, uint8_t* buffer);
bool FATReadNext(FATVolume* volume, const DirEntry* file, FilePosition* position, uint8_t* buffer, uint32_t length);

// Returns 1 if there's a file or folder of that name, 0 if there is none, or -1 if the folder can't be read.
int  FATFind(FATVolume* volume, const DirEntry* folder, const char* name, DirEntry* result);
bool FATMakeDir(FATVolume* volume, const DirEntry* parent, const char* name, DirEntry* result);                           // Also if it already exists
bool FATWriteFile(FATVolume* volume, const DirEntry* folder, const char* name, const uint8_t* data, const uint32_t size); // Never replaces a file
bool FATWriteFileFrom(FATVolume* volume, const DirEntry* folder, const char* name, const FileSource* source, const uint32_t size);
bool FATDelete(FATVolume* volume, const DirEntry* folder, const DirEntry* file); // Folders have to be empty

#endif // _BootFAT_H_
