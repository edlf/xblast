// SPDX-License-Identifier: GPL-2.0-or-later

#ifndef _FATInternal_H_
#define _FATInternal_H_

// Shared by the files of this folder

#include "BootFAT.h"

#define FAT_FIRST_CLUSTER 2
#define FAT_CHAIN_END     0xffffffff // Cut to the size of an entry

#define FAT_ATTR_HIDDEN    0x02
#define FAT_ATTR_LABEL     0x08
#define FAT_ATTR_DIRECTORY 0x10
#define FAT_ATTR_ARCHIVE   0x20

#define FAT_LAST_DATE (107 << 9 | 12 << 5 | 31) // In 2107, FAT has no more years

#define FAT_MAX_SET 10 // Entries needed for the longest name that can be created

// The result of looking for a name in a folder. Also where a new entry can go.
typedef struct {
    bool     found;
    DirEntry entry;

    uint64_t freeAddresses[FAT_MAX_SET + 1]; // Entries that follow each other. One more, to mark the end of the folder.
    uint32_t freeCount;
    bool     isEndMoved; // The free entries include the one that ended the folder

    uint32_t size; // That the folder needs for these entries
    uint32_t firstCluster, lastCluster;
    bool     isContiguous;
    bool     canGrow;
    uint32_t highestTail; // Of the short names like NAME~1.BIN
} FATSearch;

#define FAT_MAX_NAME_SET 32 // Entries of a file with the longest name, and a few more

// All the entries of a file
typedef struct {
    uint64_t addresses[FAT_MAX_NAME_SET];
    uint8_t  types[FAT_MAX_NAME_SET]; // Their first byte
    uint32_t count;
} FATEntrySet;

// BootFAT.c
bool     fatIsCluster(const FATVolume* volume, const uint32_t cluster);
bool     fatGetNextCluster(FATVolume* volume, const uint32_t cluster, uint32_t* next);
uint64_t fatClusterAddress(const FATVolume* volume, const uint32_t cluster);

// FATFolder.c
bool     fatSearchFolder(FATVolume* volume, const DirEntry* folder, const char* name, const uint32_t needed, FATSearch* search);
bool     fatFindEntrySet(FATVolume* volume, const DirEntry* folder, const DirEntry* file, FATEntrySet* set);
bool     fatFindFolderEntrySet(FATVolume* volume, const DirEntry* folder, FATEntrySet* set, DirEntry* current); // Its own. current is how it is now.
bool     fatRemoveEntrySet(FATVolume* volume, const FATEntrySet* set);
bool     fatSetEntryData(FATVolume* volume, const FATEntrySet* set, const DirEntry* file); // Where the file is, and its size
bool     fatSetEntryDate(FATVolume* volume, const FATEntrySet* set, const uint16_t date, const uint16_t time);
bool     fatCopyEntryData(FATVolume* volume, const FATEntrySet* set, uint8_t* entries, const uint32_t count); // Everything but the name, to new entries
bool     fatIsSameFile(const DirEntry* a, const DirEntry* b);
bool     fatIsEmptyFolder(FATVolume* volume, const DirEntry* folder); // False if it can't be read
bool     fatFindBitmap(FATVolume* volume, uint32_t* firstCluster, uint64_t* size);
uint32_t fatCountEntries(const FATVolume* volume, const char* name); // 0 if the name can't be used
void     fatMakeEntries(const FATVolume* volume, const char* name, const uint32_t tail, const DirEntry* file, uint8_t* entries);
void     fatMakeDotEntries(const FATVolume* volume, const DirEntry* parent, const uint32_t cluster, uint8_t* entries);
bool     fatStoreEntries(FATVolume* volume, const FATSearch* search, const uint8_t* entries, const uint32_t count);

#endif // _FATInternal_H_
