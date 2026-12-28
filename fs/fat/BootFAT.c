/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "BootFAT.h"
#include "FATInternal.h"
#include "crc32.h"
#include "stdlib.h"
#include "string.h"

#define FAT_NO_PART     0xffffffff
#define FAT_MAX_FAT12   4084 // Clusters. FAT16 starts with one more.
#define FAT_MAX_ENTRIES 0x0ffffff7

#define FAT_INFO_SIGNATURE1        0x41615252
#define FAT_INFO_SIGNATURE2        0x61417272
#define FAT_INFO_SIGNATURE2_OFFSET 484
#define FAT_INFO_FREE_OFFSET       488 // How many free clusters, then where to look for the next one
#define FAT_INFO_UNKNOWN           0xffffffff

#define EXFAT_FLAGS_OFFSET      106
#define EXFAT_FLAG_SECOND_TABLE 0x01
#define EXFAT_FLAG_DIRTY        0x02

#define MBR_SIGNATURE_OFFSET 510
#define MBR_SIGNATURE        0xAA55
#define MBR_TABLE_OFFSET     446
#define MBR_PARTITION_COUNT  4
#define MBR_TYPE_GPT         0xEE // Covers the whole drive, the real partitions are in the GPT

#define GPT_ENTRY_SIZE     128   // At least
#define GPT_MAX_TABLE_SIZE 65536 // Four times the usual one
#define GPT_READ_ONLY      (1ULL << 60)

typedef struct {
    uint8_t  jump[3];
    char     system[8];
    uint16_t sectorSize;
    uint8_t  sectorsPerCluster;
    uint16_t reservedSectors;
    uint8_t  tableCount;
    uint16_t rootEntries;
    uint16_t sectorCount16;
    uint8_t  media;
    uint16_t tableSectors16;
    uint16_t sectorsPerTrack;
    uint16_t heads;
    uint32_t hiddenSectors;
    uint32_t sectorCount32;
    // FAT32 only
    uint32_t tableSectors32;
    uint16_t flags;
    uint16_t version;
    uint32_t rootCluster;
    uint16_t infoSector;
} __attribute__((packed)) FATBootSector;

typedef struct {
    uint8_t  jump[3];
    char     system[8];
    uint8_t  zero[53];
    uint64_t partitionStart;
    uint64_t sectorCount;
    uint32_t tableStart;
    uint32_t tableSectors;
    uint32_t clusterStart;
    uint32_t clusterCount;
    uint32_t rootCluster;
    uint32_t serialNumber;
    uint16_t version;
    uint16_t flags;
    uint8_t  sectorShift;
    uint8_t  clusterShift; // In sectors
    uint8_t  tableCount;
} __attribute__((packed)) ExFATBootSector;

typedef struct {
    uint8_t  status;
    uint8_t  firstCHS[3];
    uint8_t  type;
    uint8_t  lastCHS[3];
    uint32_t firstSector;
    uint32_t sectorCount;
} __attribute__((packed)) MBRPartition;

typedef struct {
    char     signature[8];
    uint32_t revision;
    uint32_t headerSize;
    uint32_t headerChecksum; // Of the header, with 0 in this field
    uint32_t reserved;
    uint64_t sector; // Where this header is
    uint64_t otherSector;
    uint64_t firstUsableSector;
    uint64_t lastUsableSector;
    uint8_t  id[16];
    uint64_t tableSector;
    uint32_t entryCount;
    uint32_t entrySize;
    uint32_t tableChecksum;
} __attribute__((packed)) GPTHeader;

typedef struct {
    uint8_t  type[16]; // All 0 if it isn't used
    uint8_t  id[16];
    uint64_t firstSector;
    uint64_t lastSector;
    uint64_t attributes;
    uint16_t name[36];
} __attribute__((packed)) GPTPartition;

// Opening a volume

static bool               isPowerOf2(const uint32_t value) {
    return value != 0 && (value & (value - 1)) == 0;
}

static bool openExFATVolume(const uint64_t address, const ExFATBootSector *boot, FATVolume *volume) {
    uint32_t sectorSize, tableEntries;

    if (memcmp(boot->system, "EXFAT   ", sizeof(boot->system)) != 0 || boot->sectorShift < 9 || boot->sectorShift > 12 ||
        boot->clusterShift > 25 - boot->sectorShift || boot->tableStart == 0 || boot->tableSectors == 0 || boot->clusterCount == 0 ||
        boot->clusterStart <= boot->tableStart || boot->tableCount == 0 || boot->tableCount > 2) {
        return false;
    }
    sectorSize            = 1 << boot->sectorShift;

    // No more than what the table has room for. The size is limited too, so it always fits in 32 bits.
    tableEntries          = boot->tableSectors > FAT_MAX_ENTRIES / (sectorSize / 4) ? FAT_MAX_ENTRIES : boot->tableSectors * (sectorSize / 4);
    volume->isExFAT       = true;
    volume->entryBits     = 32;
    volume->clusterSize   = sectorSize << boot->clusterShift;
    volume->clusterCount  = boot->clusterCount > tableEntries - FAT_FIRST_CLUSTER ? tableEntries - FAT_FIRST_CLUSTER : boot->clusterCount;
    volume->root.start    = boot->rootCluster;
    volume->table.address = address + (uint64_t)boot->tableStart * sectorSize;
    volume->table.copies  = 1;
    if (boot->tableCount == 2) {
        volume->isReadOnly = true; // There's a second bitmap too. Never seen outside of Windows CE.
        if (boot->flags & EXFAT_FLAG_SECOND_TABLE) {
            volume->table.address += (uint64_t)boot->tableSectors * sectorSize;
        }
    }
    volume->cluster2Address = address + (uint64_t)boot->clusterStart * sectorSize;
    return true;
}

// Also checks if there's a FAT volume there at all. NTFS has 0 in most of these fields.
static bool openFATVolume(const uint64_t address, const FATBootSector *boot, FATVolume *volume) {
    const uint32_t sectorSize   = boot->sectorSize;
    const uint32_t sectorCount  = boot->sectorCount16 ? boot->sectorCount16 : boot->sectorCount32;
    const uint32_t tableSectors = boot->tableSectors16 ? boot->tableSectors16 : boot->tableSectors32;
    const bool     isFAT32      = boot->tableSectors16 == 0;
    uint64_t       tableStart   = boot->reservedSectors, rootStart, dataStart, tableEntries;
    uint32_t       rootSectors;

    if (isPowerOf2(sectorSize) == false || sectorSize < 512 || sectorSize > 4096 || isPowerOf2(boot->sectorsPerCluster) == false ||
        boot->reservedSectors == 0 || boot->tableCount == 0 || boot->tableCount > 2 || (boot->media != 0xF0 && boot->media < 0xF8) ||
        tableSectors == 0 || (isFAT32 == false && boot->rootEntries == 0)) {
        return false;
    }

    rootSectors = isFAT32 ? 0 : (boot->rootEntries * FAT_ENTRY_SIZE + sectorSize - 1) / sectorSize;
    rootStart   = tableStart + (uint64_t)tableSectors * boot->tableCount;
    dataStart   = rootStart + rootSectors;
    if (dataStart >= sectorCount) {
        return false;
    }

    volume->table.copies       = boot->tableCount;
    volume->table.copyDistance = tableSectors * sectorSize;
    // Only one of the tables is kept up to date if this is set.
    if (isFAT32 && (boot->flags & 0x80)) {
        if ((boot->flags & 0x0F) >= boot->tableCount) {
            return false;
        }
        tableStart += (uint64_t)tableSectors * (boot->flags & 0x0F);
        volume->table.copies = 1;
    }

    volume->clusterSize  = sectorSize * boot->sectorsPerCluster;
    volume->clusterCount = (sectorCount - (uint32_t)dataStart) / boot->sectorsPerCluster;
    volume->entryBits    = isFAT32 ? 32 : volume->clusterCount > FAT_MAX_FAT12 ? 16
                                                                               : 12;

    // No more than what the table has room for. The size is limited too, so it always fits in 32 bits.
    tableEntries         = (uint64_t)tableSectors * sectorSize * 8;
    tableEntries         = volume->entryBits == 32 ? tableEntries >> 5 : volume->entryBits == 16 ? tableEntries >> 4
                                                                                                 : (uint32_t)tableEntries / 12;
    if (tableEntries <= FAT_FIRST_CLUSTER) {
        return false;
    }
    if (tableEntries > FAT_MAX_ENTRIES) {
        tableEntries = FAT_MAX_ENTRIES;
    }
    if (volume->clusterCount > tableEntries - FAT_FIRST_CLUSTER) {
        volume->clusterCount = tableEntries - FAT_FIRST_CLUSTER;
    }

    volume->table.address   = address + tableStart * sectorSize;
    volume->rootAddress     = address + rootStart * sectorSize;
    volume->rootSize        = rootSectors * sectorSize;
    volume->cluster2Address = address + dataStart * sectorSize;
    volume->root.start      = isFAT32 ? boot->rootCluster : 0;
    if (isFAT32 && boot->infoSector != 0 && boot->infoSector < boot->reservedSectors) {
        volume->infoAddress = address + boot->infoSector * sectorSize;
    }
    return true;
}

static bool openVolume(const uint32_t usbDrive, const uint64_t address, const uint8_t *boot, FATVolume *volume) {
    memset(volume, 0, sizeof(*volume));
    if (openExFATVolume(address, (const ExFATBootSector *)boot, volume) == false &&
        openFATVolume(address, (const FATBootSector *)boot, volume) == false) {
        return false;
    }

    volume->usbDrive         = usbDrive;
    volume->address          = address;
    volume->root.isDirectory = true;
    volume->nextFree         = FAT_FIRST_CLUSTER;
    volume->table.size       = ((volume->clusterCount + FAT_FIRST_CLUSTER) * (volume->entryBits / 4) + 1) / 2;
    volume->table.offset     = FAT_NO_PART;
    volume->bitmap.offset    = FAT_NO_PART;
    return true;
}

static bool openPartition(const uint32_t usbDrive, const USB_STORAGE_INFO *info, const uint64_t firstSector, FATVolume *volume) {
    const uint64_t address = firstSector * info->sectorSize;
    uint8_t        boot[sizeof(ExFATBootSector)];

    return firstSector != 0 && firstSector < info->sectorCount && UsbStorageReadBytes(usbDrive, address, sizeof(boot), boot) == 0 &&
           openVolume(usbDrive, address, boot, volume);
}

// Returns the partitions, or NULL if anything is wrong with them. They have to be freed.
static uint8_t *readGPT(const uint32_t usbDrive, const USB_STORAGE_INFO *info, const uint64_t sector, GPTHeader *header) {
    uint8_t  buffer[512];
    uint8_t *table;
    uint32_t checksum, tableSize;

    if (UsbStorageReadBytes(usbDrive, sector * info->sectorSize, sizeof(buffer), buffer) != 0) {
        return NULL;
    }
    memcpy(header, buffer, sizeof(*header));
    if (memcmp(header->signature, "EFI PART", sizeof(header->signature)) != 0 || header->sector != sector ||
        header->headerSize < sizeof(*header) || header->headerSize > sizeof(buffer)) {
        return NULL;
    }
    checksum                              = header->headerChecksum;
    ((GPTHeader *)buffer)->headerChecksum = 0;
    if (~crc32buf(buffer, header->headerSize) != checksum) {
        return NULL;
    }

    if (header->entrySize < GPT_ENTRY_SIZE || header->entrySize > GPT_MAX_TABLE_SIZE || header->entryCount == 0 ||
        header->entryCount > GPT_MAX_TABLE_SIZE / header->entrySize || header->tableSector >= info->sectorCount) {
        return NULL;
    }
    tableSize = header->entryCount * header->entrySize;
    table     = malloc(tableSize);
    if (table != NULL && (UsbStorageReadBytes(usbDrive, header->tableSector * info->sectorSize, tableSize, table) != 0 ||
                          ~crc32buf(table, tableSize) != header->tableChecksum)) {
        free(table);
        table = NULL;
    }
    return table;
}

static bool openGPTVolume(const uint32_t usbDrive, const USB_STORAGE_INFO *info, FATVolume *volume) {
    static const uint8_t unused[16]    = {0};
    // Has a FAT volume with boot loaders. It's often the first partition, but nobody keeps files in there.
    static const uint8_t efiSystem[16] = {0x28, 0x73, 0x2A, 0xC1, 0x1F, 0xF8, 0xD2, 0x11, 0xBA, 0x4B, 0x00, 0xA0, 0xC9, 0x3E, 0xC9, 0x3B};
    GPTHeader            header;
    uint8_t             *table  = readGPT(usbDrive, info, 1, &header);
    bool                 isOpen = false;

    if (table == NULL) {
        table = readGPT(usbDrive, info, info->sectorCount - 1, &header); // The backup
    }
    if (table == NULL) {
        return false;
    }

    for (uint32_t i = 0; i < header.entryCount && isOpen == false; i++) {
        const GPTPartition *partition = (const GPTPartition *)&table[i * header.entrySize];

        if (memcmp(partition->type, unused, sizeof(unused)) != 0 && memcmp(partition->type, efiSystem, sizeof(efiSystem)) != 0 &&
            openPartition(usbDrive, info, partition->firstSector, volume)) {
            volume->isReadOnly = volume->isReadOnly || (partition->attributes & GPT_READ_ONLY) != 0;
            isOpen             = true;
        }
    }
    free(table);
    return isOpen;
}

// The first volume of the drive that can be used. It takes the whole drive, or it's in the partition table.
bool FATOpenUSBDrive(const uint32_t usbDrive, const USB_STORAGE_INFO *info, FATVolume *volume) {
    uint8_t sector[512];
    bool    hasGPT = false;

    if (UsbStorageReadBytes(usbDrive, 0, sizeof(sector), sector) != 0) {
        return false;
    }
    if (openVolume(usbDrive, 0, sector, volume)) {
        return true;
    }
    if (*(const uint16_t *)&sector[MBR_SIGNATURE_OFFSET] != MBR_SIGNATURE) {
        return false;
    }

    for (int i = 0; i < MBR_PARTITION_COUNT; i++) {
        const MBRPartition *partition = &((const MBRPartition *)&sector[MBR_TABLE_OFFSET])[i];

        // Other than that, what's in the partition says more than its type.
        if (partition->type == MBR_TYPE_GPT) {
            hasGPT = true;
        } else if (partition->type != 0 && openPartition(usbDrive, info, partition->firstSector, volume)) {
            return true;
        }
    }
    return hasGPT && openGPTVolume(usbDrive, info, volume);
}

// Tables and clusters

static uint32_t partLength(const FATTable *table) {
    return table->size - table->offset < FAT_PART_SIZE ? table->size - table->offset : FAT_PART_SIZE;
}

static bool saveTable(const FATVolume *volume, FATTable *table) {
    if (table->isChanged == false) {
        return true;
    }
    table->isChanged = false;
    for (uint32_t i = 0; i < table->copies; i++) {
        if (UsbStorageWriteBytes(volume->usbDrive, table->address + (uint64_t)i * table->copyDistance + table->offset, partLength(table), table->part) != 0) {
            table->offset = FAT_NO_PART; // No idea what's on the drive now
            return false;
        }
    }
    return true;
}

// Returns where a byte of the table is in memory, or NULL if it can't be read.
static uint8_t *tableByte(const FATVolume *volume, FATTable *table, const uint32_t offset) {
    const uint32_t start = offset - offset % FAT_PART_SIZE;

    if (start != table->offset) {
        if (saveTable(volume, table) == false) {
            return NULL;
        }
        table->offset = start;
        if (UsbStorageReadBytes(volume->usbDrive, table->address + start, partLength(table), table->part) != 0) {
            table->offset = FAT_NO_PART;
            return NULL;
        }
    }
    return &table->part[offset - start];
}

bool fatIsCluster(const FATVolume *volume, const uint32_t cluster) {
    return cluster >= FAT_FIRST_CLUSTER && cluster - FAT_FIRST_CLUSTER < volume->clusterCount;
}

uint64_t fatClusterAddress(const FATVolume *volume, const uint32_t cluster) {
    return volume->cluster2Address + (uint64_t)(cluster - FAT_FIRST_CLUSTER) * volume->clusterSize;
}

// Bits of the entry that belong to the cluster, once its bytes are put together
static uint32_t entryMask(const FATVolume *volume, const uint32_t cluster) {
    switch (volume->entryBits) {
    case 12:
        return (cluster & 1) ? 0xFFF0 : 0x0FFF; // Two entries share a byte
    case 16:
        return 0xFFFF;
    default:
        return volume->isExFAT ? 0xFFFFFFFF : 0x0FFFFFFF; // FAT32 doesn't use the highest 4 bits
    }
}

static uint32_t entryOffset(const FATVolume *volume, const uint32_t cluster) {
    return cluster * (volume->entryBits / 4) / 2;
}

static int entryBytes(const FATVolume *volume) {
    return (volume->entryBits + 7) / 8;
}

// next isn't a valid cluster at the end of the chain, or if the chain is damaged. It's 0 if the cluster is free.
bool fatGetNextCluster(FATVolume *volume, const uint32_t cluster, uint32_t *next) {
    uint32_t value = 0;

    for (int i = 0; i < entryBytes(volume); i++) {
        const uint8_t *byte = tableByte(volume, &volume->table, entryOffset(volume, cluster) + i);

        if (byte == NULL) {
            return false;
        }
        value |= (uint32_t)*byte << (8 * i);
    }
    value &= entryMask(volume, cluster);
    *next = (volume->entryBits == 12 && (cluster & 1)) ? value >> 4 : value;
    return true;
}

// Only in memory until saveTables()
static bool setNextCluster(FATVolume *volume, const uint32_t cluster, const uint32_t next) {
    const uint32_t mask  = entryMask(volume, cluster);
    const uint32_t value = ((volume->entryBits == 12 && (cluster & 1)) ? next << 4 : next) & mask;

    for (int i = 0; i < entryBytes(volume); i++) {
        uint8_t *byte = tableByte(volume, &volume->table, entryOffset(volume, cluster) + i);

        if (byte == NULL) {
            return false;
        }
        *byte                   = (*byte & ~(mask >> (8 * i))) | value >> (8 * i);
        volume->table.isChanged = true;
    }
    return true;
}

static bool saveTables(FATVolume *volume) {
    return saveTable(volume, &volume->bitmap) && saveTable(volume, &volume->table) && UsbStorageFlush(volume->usbDrive) == 0;
}

// Forget what wasn't saved.
static void dropTables(FATVolume *volume) {
    volume->table.isChanged  = false;
    volume->table.offset     = FAT_NO_PART;
    volume->bitmap.isChanged = false;
    volume->bitmap.offset    = FAT_NO_PART;
}

// Files

// Read the next part of a file.
bool FATReadNext(FATVolume *volume, const DirEntry *file, FilePosition *position, uint8_t *buffer, uint32_t length) {
    const uint32_t written = file->size - file->unwritten;
    uint32_t       remaining, empty;

    if (file->unwritten > file->size || length > file->size - position->offset) {
        return false;
    }
    remaining = position->offset < written ? written - position->offset : 0;
    remaining = length < remaining ? length : remaining;
    empty     = length - remaining;
    memset(&buffer[remaining], 0, empty);

    while (remaining > 0) {
        uint64_t address = 0;
        uint32_t run     = 0;

        // Clusters can be as small as a sector. Read the ones that follow each other at once.
        do {
            const uint32_t inCluster = position->offset % volume->clusterSize;
            const uint32_t left      = volume->clusterSize - inCluster;
            const uint32_t part      = remaining - run < left ? remaining - run : left;
            uint32_t       next      = position->cluster;

            if (position->offset == 0) {
                next = file->start;
            } else if (inCluster == 0 && file->isContiguous) {
                next = position->cluster + 1;
            } else if (inCluster == 0 && fatGetNextCluster(volume, position->cluster, &next) == false) {
                return false;
            }
            if (run > 0 && next != position->cluster + 1) {
                break;
            }
            if (fatIsCluster(volume, next) == false) {
                return false; // The file is longer than its chain
            }
            if (run == 0) {
                address = fatClusterAddress(volume, next) + inCluster;
            }
            position->cluster = next;
            position->offset += part;
            run += part;
        } while (run < remaining);

        // Never report a partially read file as good, it could end up in flash.
        if (UsbStorageReadBytes(volume->usbDrive, address, run, buffer) != 0) {
            return false;
        }
        buffer += run;
        remaining -= run;
    }
    position->offset += empty;
    return true;
}

// Read a whole file. buffer must be able to hold file->size bytes.
bool FATReadFile(FATVolume *volume, const DirEntry *file, uint8_t *buffer) {
    FilePosition position = {0};

    return FATReadNext(volume, file, &position, buffer, file->size);
}

// Writing
//
// Every change reaches the drive in an order that unplugging it can't break: the data, then the table, then the folder
// entry. At worst, some clusters are marked as used without belonging to a file.

// What isn't needed for reading
static bool prepareWriting(FATVolume *volume) {
    uint32_t cluster, next, info[2];
    uint64_t size;

    dropTables(volume);
    if (volume->isReadOnly) {
        return false;
    }

    if (volume->isExFAT && volume->bitmap.size == 0) {
        const uint32_t needed = (volume->clusterCount + 7) / 8;

        if (fatFindBitmap(volume, &cluster, &size) == false || size < needed || fatIsCluster(volume, cluster) == false) {
            return false;
        }
        // It could be scattered, but nothing does that.
        for (uint32_t i = 1; i < (needed + volume->clusterSize - 1) / volume->clusterSize; i++) {
            if (fatGetNextCluster(volume, cluster + i - 1, &next) == false || next != cluster + i || fatIsCluster(volume, next) == false) {
                return false;
            }
        }
        volume->bitmap.address = fatClusterAddress(volume, cluster);
        volume->bitmap.copies  = 1;
        volume->bitmap.size    = needed;
    }

    if (volume->infoAddress != 0) {
        if (UsbStorageReadBytes(volume->usbDrive, volume->infoAddress, 4, &info[0]) != 0 ||
            UsbStorageReadBytes(volume->usbDrive, volume->infoAddress + FAT_INFO_SIGNATURE2_OFFSET, 4, &info[1]) != 0) {
            return false;
        }
        if (info[0] != FAT_INFO_SIGNATURE1 || info[1] != FAT_INFO_SIGNATURE2) {
            volume->infoAddress = 0;
        } else if (UsbStorageReadBytes(volume->usbDrive, volume->infoAddress + FAT_INFO_FREE_OFFSET, sizeof(info), info) != 0) {
            return false;
        } else if (fatIsCluster(volume, info[1])) {
            volume->nextFree = info[1];
        }
    }
    return true;
}

static bool isFreeCluster(FATVolume *volume, const uint32_t cluster, bool *isFree) {
    uint32_t next;

    if (volume->isExFAT) {
        const uint32_t bit  = cluster - FAT_FIRST_CLUSTER;
        const uint8_t *byte = tableByte(volume, &volume->bitmap, bit / 8);

        if (byte == NULL) {
            return false;
        }
        *isFree = (*byte & 1 << bit % 8) == 0;
        return true;
    }

    if (fatGetNextCluster(volume, cluster, &next) == false) {
        return false;
    }
    *isFree = next == 0;
    return true;
}

static bool setBitmap(FATVolume *volume, const uint32_t cluster, const bool isUsed) {
    const uint32_t bit  = cluster - FAT_FIRST_CLUSTER;
    uint8_t       *byte = tableByte(volume, &volume->bitmap, bit / 8);

    if (byte == NULL) {
        return false;
    }
    *byte                    = isUsed ? *byte | 1 << bit % 8 : *byte & ~(1 << bit % 8);
    volume->bitmap.isChanged = true;
    return true;
}

// Nothing is marked as used yet.
static bool findFreeClusters(FATVolume *volume, uint32_t *clusters, const uint32_t count) {
    uint32_t cluster = volume->nextFree;
    uint32_t found   = 0;

    for (uint32_t i = 0; i < volume->clusterCount && found < count; i++, cluster++) {
        bool isFree;

        if (fatIsCluster(volume, cluster) == false) {
            cluster = FAT_FIRST_CLUSTER;
        }
        if (isFreeCluster(volume, cluster, &isFree) == false) {
            return false;
        }
        if (isFree) {
            clusters[found++] = cluster;
        }
    }
    return found == count;
}

static bool chainClusters(FATVolume *volume, const uint32_t *clusters, const uint32_t count) {
    for (uint32_t i = 0; i < count; i++) {
        if (setNextCluster(volume, clusters[i], i + 1 < count ? clusters[i + 1] : FAT_CHAIN_END) == false) {
            return false;
        }
        if (volume->isExFAT && setBitmap(volume, clusters[i], true) == false) {
            return false;
        }
    }
    return saveTables(volume);
}

static bool freeClusters(FATVolume *volume, const DirEntry *file, uint32_t *freed) {
    const uint32_t count   = file->size / volume->clusterSize + (file->size % volume->clusterSize != 0);
    uint32_t       cluster = file->start;

    // An entry is free once it was visited, so a chain that loops ends too.
    for (*freed = 0; fatIsCluster(volume, cluster) && (file->isContiguous == false || *freed < count); (*freed)++) {
        uint32_t next = cluster + 1;

        if (file->isContiguous == false && (fatGetNextCluster(volume, cluster, &next) == false || setNextCluster(volume, cluster, 0) == false)) {
            return false;
        }
        if (volume->isExFAT && setBitmap(volume, cluster, false) == false) {
            return false;
        }
        cluster = next;
    }
    return saveTables(volume);
}

#define FAT_WRITE_STEP 65536

static bool writeClusters(const FATVolume *volume, const uint32_t *clusters, const FileSource *source, uint32_t size) {
    uint8_t *buffer = malloc(size < FAT_WRITE_STEP ? size : FAT_WRITE_STEP);
    bool     result = buffer != NULL;

    while (size > 0 && result) {
        const uint32_t first  = *clusters;
        uint32_t       length = 0;

        // The ones that follow each other at once
        do {
            length += (size - length < volume->clusterSize) ? size - length : volume->clusterSize;
            clusters++;
        } while (length < size && length < FAT_WRITE_STEP && *clusters == clusters[-1] + 1);

        for (uint32_t offset = 0; offset < length && result; offset += FAT_WRITE_STEP) {
            const uint32_t step = length - offset < FAT_WRITE_STEP ? length - offset : FAT_WRITE_STEP;

            result              = source->read(source->context, buffer, step) &&
                     UsbStorageWriteBytes(volume->usbDrive, fatClusterAddress(volume, first) + offset, step, buffer) == 0;
        }
        size -= length;
    }
    free(buffer);
    return result;
}

static bool clearCluster(const FATVolume *volume, const uint32_t cluster) {
    const uint32_t step   = volume->clusterSize < 65536 ? volume->clusterSize : 65536;
    uint8_t       *zeroes = calloc(1, step);
    bool           result = zeroes != NULL;

    for (uint32_t offset = 0; offset < volume->clusterSize && result; offset += step) {
        result = UsbStorageWriteBytes(volume->usbDrive, fatClusterAddress(volume, cluster) + offset, step, zeroes) == 0;
    }
    free(zeroes);
    return result;
}

// Tells a PC to check the drive, if it was unplugged while something was being written.
static bool setDirty(const FATVolume *volume, const bool isDirty, bool *wasDirty) {
    const uint64_t address = volume->address + EXFAT_FLAGS_OFFSET;
    uint8_t        flags;

    if (volume->isExFAT == false) {
        *wasDirty = false;
        return true;
    }
    if (UsbStorageReadBytes(volume->usbDrive, address, 1, &flags) != 0) {
        return false;
    }
    *wasDirty = (flags & EXFAT_FLAG_DIRTY) != 0;
    flags     = isDirty ? flags | EXFAT_FLAG_DIRTY : flags & ~EXFAT_FLAG_DIRTY;
    return UsbStorageWriteBytes(volume->usbDrive, address, 1, &flags) == 0 && UsbStorageFlush(volume->usbDrive) == 0;
}

// FAT32 keeps the number of free clusters. A PC can find it out again, so it doesn't matter if this fails.
// used is negative if some were freed.
static void updateInfo(FATVolume *volume, const int32_t used, const uint32_t next) {
    uint32_t info[2];
    int64_t  left;

    volume->nextFree = next;
    if (volume->infoAddress == 0 || UsbStorageReadBytes(volume->usbDrive, volume->infoAddress + FAT_INFO_FREE_OFFSET, sizeof(info), info) != 0) {
        return;
    }
    left    = (int64_t)info[0] - used;
    info[0] = (info[0] > volume->clusterCount || left < 0 || left > volume->clusterCount) ? FAT_INFO_UNKNOWN : left;
    info[1] = next;
    UsbStorageWriteBytes(volume->usbDrive, volume->infoAddress + FAT_INFO_FREE_OFFSET, sizeof(info), info);
    UsbStorageFlush(volume->usbDrive);
}

// Put a new file or folder in the place found by fatSearchFolder(). clusters are free ones: those of the file, then one
// for the parent folder if it has to grow.
static bool storeFile(FATVolume *volume, const DirEntry *parent, const char *name, FATSearch *search, const uint32_t needed,
                      const DirEntry *file, const FileSource *source, const uint32_t *clusters, const uint32_t fileClusters) {
    uint8_t entries[FAT_MAX_SET * FAT_ENTRY_SIZE], dotEntries[2 * FAT_ENTRY_SIZE];

    if (file->isDirectory) {
        fatMakeDotEntries(volume, parent, file->start, dotEntries);
        if (clearCluster(volume, file->start) == false ||
            (volume->isExFAT == false && UsbStorageWriteBytes(volume->usbDrive, fatClusterAddress(volume, file->start), sizeof(dotEntries), dotEntries) != 0)) {
            return false;
        }
    } else if (writeClusters(volume, clusters, source, file->size) == false) {
        return false;
    }
    if (UsbStorageFlush(volume->usbDrive) != 0 || chainClusters(volume, clusters, fileClusters) == false) {
        return false;
    }

    if (search->freeCount < needed) {
        const uint32_t added = clusters[fileClusters];

        if (clearCluster(volume, added) == false || UsbStorageFlush(volume->usbDrive) != 0 || chainClusters(volume, &added, 1) == false ||
            setNextCluster(volume, search->lastCluster, added) == false || saveTables(volume) == false) {
            return false;
        }
        for (uint32_t offset = 0; search->freeCount <= needed; offset += FAT_ENTRY_SIZE) {
            search->freeAddresses[search->freeCount++] = fatClusterAddress(volume, added) + offset;
        }
    }

    fatMakeEntries(volume, name, search->highestTail + 1, file, entries);
    return fatStoreEntries(volume, search, entries, needed);
}

// source is NULL for a folder
static bool createFile(FATVolume *volume, const DirEntry *parent, const char *name, FATSearch *search, const uint32_t needed,
                       const FileSource *source, const uint32_t size, DirEntry *file) {
    const uint32_t fileClusters = source == NULL ? 1 : size / volume->clusterSize + (size % volume->clusterSize != 0);
    const uint32_t count        = fileClusters + (search->freeCount < needed);
    uint32_t      *clusters;
    bool           wasDirty, ignored, result;

    if (search->freeCount < needed && search->canGrow == false) {
        return false;
    }
    clusters = malloc(count * sizeof(uint32_t));
    if (clusters == NULL) {
        return false;
    }

    // Nothing is changed if the drive is full.
    result = findFreeClusters(volume, clusters, count) && setDirty(volume, true, &wasDirty);
    if (result) {
        memset(file, 0, sizeof(*file));
        file->isDirectory = source == NULL;
        file->start       = fileClusters != 0 ? clusters[0] : 0;
        file->size        = source != NULL ? size : volume->isExFAT ? volume->clusterSize
                                                                    : 0;

        result            = storeFile(volume, parent, name, search, needed, file, source, clusters, fileClusters);
        if (result) {
            if (count != 0) {
                updateInfo(volume, count, clusters[count - 1]);
            }
            result = wasDirty || setDirty(volume, false, &ignored);
        }
    }
    dropTables(volume);
    free(clusters);
    return result;
}

int FATFind(FATVolume *volume, const DirEntry *folder, const char *name, DirEntry *result) {
    FATSearch search;

    if (fatSearchFolder(volume, folder, name, 1, &search) == false) {
        return -1;
    }
    *result = search.entry;
    return search.found;
}

bool FATMakeDir(FATVolume *volume, const DirEntry *parent, const char *name, DirEntry *result) {
    const uint32_t needed = fatCountEntries(volume, name);
    FATSearch      search;

    if (needed == 0 || prepareWriting(volume) == false || fatSearchFolder(volume, parent, name, needed, &search) == false) {
        return false;
    }
    if (search.found) {
        *result = search.entry;
        return search.entry.isDirectory;
    }
    return createFile(volume, parent, name, &search, needed, NULL, 0, result);
}

bool FATWriteFileFrom(FATVolume *volume, const DirEntry *folder, const char *name, const FileSource *source, const uint32_t size) {
    const uint32_t needed = fatCountEntries(volume, name);
    FATSearch      search;
    DirEntry       file;

    if (needed == 0 || prepareWriting(volume) == false || fatSearchFolder(volume, folder, name, needed, &search) == false || search.found) {
        return false;
    }
    return createFile(volume, folder, name, &search, needed, source, size, &file);
}

bool FATWriteFile(FATVolume *volume, const DirEntry *folder, const char *name, const uint8_t *data, const uint32_t size) {
    const FileSource source = {.read = readFromMemory, .context = &data};

    return size != 0 && FATWriteFileFrom(volume, folder, name, &source, size);
}

bool FATDelete(FATVolume *volume, const DirEntry *folder, const DirEntry *file) {
    FATEntrySet set;
    uint32_t    freed;
    bool        wasDirty, ignored, result;

    // A folder without a cluster is a damaged one, it would be the root.
    if (file->isDirectory && (fatIsCluster(volume, file->start) == false || file->start == volume->root.start || fatIsEmptyFolder(volume, file) == false)) {
        return false;
    }
    if (prepareWriting(volume) == false || fatFindEntrySet(volume, folder, file, &set) == false || setDirty(volume, true, &wasDirty) == false) {
        return false;
    }

    result = fatRemoveEntrySet(volume, &set);
    // It's gone. If this fails, some space is lost and exFAT drives stay marked for a check.
    if (result && freeClusters(volume, file, &freed)) {
        if (freed != 0) {
            updateInfo(volume, -(int32_t)freed, file->start);
        }
        if (wasDirty == false) {
            setDirty(volume, false, &ignored);
        }
    }
    dropTables(volume);
    return result;
}
