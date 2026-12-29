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
#define FAT_WRITE_NAME_MAX 109 // Longest name that can be created. One less than what can be shown, those may have been cut.
#define FAT_BUFFER_SIZE    65536
#define FAT_ENTRY_SIZE     32

// Something too big to be kept in memory. Only a part of it is.
typedef struct {
    uint64_t address; // In bytes, from the start of the drive
    uint32_t size;
    uint32_t copies; // One after the other. Only the first one is read.
    uint32_t copyDistance;
    uint32_t offset; // Of the part in memory
    bool     isChanged;
    uint32_t losses; // How often changes didn't reach the drive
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

    // Free clusters before nextUncounted. FATGetFreeSpace() counts the rest.
    uint32_t freeCount, nextUncounted;
    uint32_t countLosses; // Of the tables, when it was started

    // exFAT drives are marked while something is being changed
    uint32_t changing; // How many are changing something
    bool     staysDirty;

    uint8_t  folderPart[FAT_PART_SIZE];
} FATVolume;

// A file that is written piece by piece. Several can be written at the same time.
typedef struct {
    FATVolume* volume;
    DirEntry   folder;
    char       name[DIRENTRY_NAME_MAX + 1];
    uint8_t*   buffer; // The end of the file, that isn't on the drive yet
    uint32_t   bufferUsed;
    uint32_t   firstCluster, lastCluster; // New ones, 0 if there's none
    uint32_t   clusterCount;
    uint32_t   size;
    uint32_t   losses; // Of the tables, when it was started

    // From FATContinueFile(), 0 for a new file
    DirEntry   old;
    uint32_t   oldLastCluster;
} FATNewFile;

bool FATOpenUSBDrive(const uint32_t usbDrive, const USB_STORAGE_INFO* info, FATVolume* volume); // After UsbStorageOpen()

// In bytes. All the entries have to be read the first time, that can be several MB: no more than maxLength bytes of them
// are read at once. Returns 1 when it's done, 0 if there's more to read, or -1 if it fails.
int  FATGetFreeSpace(FATVolume* volume, uint32_t maxLength, uint64_t* size);

int  FATReadDir(FATVolume* volume, const DirEntry* folder, DirEntry* entries, int maxEntries);
bool FATReadFile(FATVolume* volume, const DirEntry* file, uint8_t* buffer);
bool FATReadNext(FATVolume* volume, const DirEntry* file, FilePosition* position, uint8_t* buffer, uint32_t length);
bool FATSeek(FATVolume* volume, const DirEntry* file, FilePosition* position, uint32_t offset);

// Returns 1 if there's a file or folder of that name, 0 if there is none, or -1 if the folder can't be read.
int  FATFind(FATVolume* volume, const DirEntry* folder, const char* name, DirEntry* result);
bool FATMakeDir(FATVolume* volume, const DirEntry* parent, const char* name, DirEntry* result);                           // Also if it already exists
bool FATWriteFile(FATVolume* volume, const DirEntry* folder, const char* name, const uint8_t* data, const uint32_t size); // Never replaces a file
bool FATWriteFileFrom(FATVolume* volume, const DirEntry* folder, const char* name, const FileSource* source, const uint32_t size);
bool FATDelete(FATVolume* volume, const DirEntry* folder, const DirEntry* file);                                               // Folders have to be empty
bool FATMove(FATVolume* volume, const DirEntry* folder, const DirEntry* file, const DirEntry* newFolder, const char* newName); // Never replaces a file
bool FATSetDate(FATVolume* volume, const DirEntry* folder, const DirEntry* file, uint16_t date, uint16_t time);                // Like in DirEntry

// Nothing is in the folder until FATFinishFile(). It replaces an older file of the same name, that one stays until then.
// The folder must not be deleted until then. Always call one of the last two after one of the first two returned true.
bool FATStartFile(FATVolume* volume, const DirEntry* folder, const char* name, FATNewFile* file);
bool FATContinueFile(FATVolume* volume, const DirEntry* folder, const DirEntry* existing, FATNewFile* file); // At its end. The old part never changes.
bool FATAppend(FATNewFile* file, const uint8_t* data, uint32_t length);
bool FATFinishFile(FATNewFile* file); // Also cancels it if it fails
void FATCancelFile(FATNewFile* file);

#endif // _BootFAT_H_
