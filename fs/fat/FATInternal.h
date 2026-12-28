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

#define FAT_MAX_SET 8 // Entries needed for the longest name that can be created

// The result of looking for a name in a folder. Also where a new entry can go.
typedef struct {
    bool         found;
    DirEntry     entry;

    uint64_t     freeAddresses[FAT_MAX_SET + 1]; // Entries that follow each other. One more, to mark the end of the folder.
    unsigned int freeCount;
    bool         isEndMoved; // The free entries include the one that ended the folder

    uint32_t     lastCluster;
    bool         canGrow;
    unsigned int highestTail; // Of the short names like NAME~1.BIN
} FATSearch;

// BootFAT.c
bool         fatIsCluster(const FATVolume *volume, const uint32_t cluster);
bool         fatGetNextCluster(FATVolume *volume, const uint32_t cluster, uint32_t *next);
uint64_t     fatClusterAddress(const FATVolume *volume, const uint32_t cluster);

// FATFolder.c
bool         fatSearchFolder(FATVolume *volume, const DirEntry *folder, const char *name, const unsigned int needed, FATSearch *search);
bool         fatFindBitmap(FATVolume *volume, uint32_t *firstCluster, uint64_t *size);
unsigned int fatCountEntries(const FATVolume *volume, const char *name); // 0 if the name can't be used
void         fatMakeEntries(const FATVolume *volume, const char *name, const unsigned int tail, const DirEntry *file, unsigned char *entries);
void         fatMakeDotEntries(const FATVolume *volume, const DirEntry *parent, const uint32_t cluster, unsigned char *entries);
bool         fatStoreEntries(FATVolume *volume, const FATSearch *search, const unsigned char *entries, const unsigned int count);

#endif // _FATInternal_H_
