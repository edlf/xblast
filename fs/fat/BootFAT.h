#ifndef _BootFAT_H_
#define _BootFAT_H_

// FAT12, FAT16 and FAT32 on USB drives, with long file names. Read only.

#include "dirEntry.h"
#include "drivers/usb/sys/usbstorage.h"
#include <stdbool.h>
#include <stdint.h>

#define FAT_TABLE_CACHE_SIZE 4096

typedef struct {
    unsigned int  usbDrive;
    unsigned int  entryBits;    // Size of a table entry: 12, 16 or 32
    uint32_t      clusterSize;  // In bytes
    uint32_t      clusterCount; // The first one is number 2
    DirEntry      root;

    // In bytes, from the start of the drive
    uint64_t      tableAddress;
    uint64_t      rootAddress; // Only for FAT12 and FAT16, it's a folder like any other on FAT32
    uint64_t      cluster2Address;

    uint32_t      rootSize;
    uint32_t      tableSize;

    // Last part read from the table. It can be hundreds of MB on big drives.
    uint32_t      cacheOffset;
    unsigned char cache[FAT_TABLE_CACHE_SIZE];
} FATVolume;

bool FATOpenUSBDrive(const unsigned int usbDrive, const USB_STORAGE_INFO *info, FATVolume *volume); // After UsbStorageOpen()
int  FATReadDir(FATVolume *volume, const DirEntry *folder, DirEntry *entries, int maxEntries);
bool FATReadFile(FATVolume *volume, const DirEntry *file, unsigned char *buffer);

#endif // _BootFAT_H_
