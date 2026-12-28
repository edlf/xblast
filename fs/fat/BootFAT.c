/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "BootFAT.h"
#include "stdlib.h"
#include "string.h"

#define FAT_NO_CACHE        0xffffffff
#define FAT_FIRST_CLUSTER   2
#define FAT_MAX_FAT12       4084 // Clusters. FAT16 starts with one more.
#define FAT_MAX_FOLDER_SIZE (65536 * sizeof(FATDirEntry))
#define FAT_READ_SIZE       4096 // Folders are read in parts of that size

// First byte of a name
#define FAT_NAME_END     0x00 // Nothing after this one
#define FAT_NAME_DELETED 0xE5
#define FAT_NAME_E5      0x05 // Stands for a real 0xE5

#define FAT_ATTR_HIDDEN    0x02
#define FAT_ATTR_LABEL     0x08
#define FAT_ATTR_DIRECTORY 0x10
#define FAT_ATTR_LONG_NAME 0x0F
#define FAT_ATTR_MASK      0x3F

// Windows doesn't store a long name when only the case is missing
#define FAT_CASE_LOWER_NAME      0x08
#define FAT_CASE_LOWER_EXTENSION 0x10

#define FAT_LONG_NAME_LAST  0x40
#define FAT_LONG_NAME_CHARS 13 // In each entry

#define MBR_SIGNATURE_OFFSET 510
#define MBR_SIGNATURE        0xAA55
#define MBR_TABLE_OFFSET     446
#define MBR_PARTITION_COUNT  4

typedef struct {
    unsigned char jump[3];
    char          system[8];
    uint16_t      sectorSize;
    unsigned char sectorsPerCluster;
    uint16_t      reservedSectors;
    unsigned char tableCount;
    uint16_t      rootEntries;
    uint16_t      sectorCount16;
    unsigned char media;
    uint16_t      tableSectors16;
    uint16_t      sectorsPerTrack;
    uint16_t      heads;
    uint32_t      hiddenSectors;
    uint32_t      sectorCount32;
    // FAT32 only
    uint32_t      tableSectors32;
    uint16_t      flags;
    uint16_t      version;
    uint32_t      rootCluster;
} __attribute__((packed)) FATBootSector;

typedef struct {
    unsigned char name[11];
    unsigned char attributes;
    unsigned char nameCase;
    unsigned char creationTenths;
    uint16_t      creationTime;
    uint16_t      creationDate;
    uint16_t      accessDate;
    uint16_t      firstClusterHigh; // FAT32 only
    uint16_t      updateTime;
    uint16_t      updateDate;
    uint16_t      firstCluster;
    uint32_t      size;
} __attribute__((packed)) FATDirEntry;

typedef struct {
    unsigned char order;
    uint16_t      name1[5];
    unsigned char attributes;
    unsigned char type;
    unsigned char checksum; // Of the short name it belongs to
    uint16_t      name2[6];
    uint16_t      firstCluster;
    uint16_t      name3[2];
} __attribute__((packed)) FATLongNameEntry;

typedef struct {
    unsigned char status;
    unsigned char firstCHS[3];
    unsigned char type;
    unsigned char lastCHS[3];
    uint32_t      firstSector;
    uint32_t      sectorCount;
} __attribute__((packed)) MBRPartition;

// A long name comes in several entries before the short one, last part first.
typedef struct {
    char          name[DIRENTRY_NAME_MAX + 1];
    unsigned char next; // Expected order of the next entry, 0 when the name is complete
    unsigned char checksum;
    bool          isValid;
} LongName;

static bool isPowerOf2(const uint32_t value) {
    return value != 0 && (value & (value - 1)) == 0;
}

// Also checks if there's a FAT volume there at all. exFAT and NTFS have 0 in most of these fields.
static bool openVolume(const unsigned int usbDrive, const uint64_t address, const FATBootSector *boot, FATVolume *volume) {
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

    rootSectors = isFAT32 ? 0 : (boot->rootEntries * sizeof(FATDirEntry) + sectorSize - 1) / sectorSize;
    rootStart   = tableStart + (uint64_t)tableSectors * boot->tableCount;
    dataStart   = rootStart + rootSectors;
    if (dataStart >= sectorCount) {
        return false;
    }

    // Only one of the tables is kept up to date if this is set.
    if (isFAT32 && (boot->flags & 0x80)) {
        if ((boot->flags & 0x0F) >= boot->tableCount) {
            return false;
        }
        tableStart += (uint64_t)tableSectors * (boot->flags & 0x0F);
    }

    memset(volume, 0, sizeof(*volume));
    volume->usbDrive     = usbDrive;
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
    if (tableEntries > 0x0ffffff7) {
        tableEntries = 0x0ffffff7;
    }
    if (volume->clusterCount > tableEntries - FAT_FIRST_CLUSTER) {
        volume->clusterCount = tableEntries - FAT_FIRST_CLUSTER;
    }

    volume->tableSize        = ((volume->clusterCount + FAT_FIRST_CLUSTER) * (volume->entryBits / 4) + 1) / 2;
    volume->tableAddress     = address + tableStart * sectorSize;
    volume->rootAddress      = address + rootStart * sectorSize;
    volume->rootSize         = rootSectors * sectorSize;
    volume->cluster2Address  = address + dataStart * sectorSize;
    volume->cacheOffset      = FAT_NO_CACHE;
    volume->root.isDirectory = true;
    volume->root.start       = isFAT32 ? boot->rootCluster : 0;
    return true;
}

// The first FAT volume of the drive. It takes the whole drive, or it's in the partition table.
bool FATOpenUSBDrive(const unsigned int usbDrive, const USB_STORAGE_INFO *info, FATVolume *volume) {
    unsigned char sector[512], boot[sizeof(FATBootSector)];

    if (UsbStorageReadBytes(usbDrive, 0, sizeof(sector), sector) != 0) {
        return false;
    }
    if (openVolume(usbDrive, 0, (const FATBootSector *)sector, volume)) {
        return true;
    }
    if (*(const uint16_t *)&sector[MBR_SIGNATURE_OFFSET] != MBR_SIGNATURE) {
        return false;
    }

    for (int i = 0; i < MBR_PARTITION_COUNT; i++) {
        const MBRPartition *partition = &((const MBRPartition *)&sector[MBR_TABLE_OFFSET])[i];
        const uint64_t      address   = (uint64_t)partition->firstSector * info->sectorSize;

        // What's in the partition says more than its type.
        if (partition->type != 0 && partition->firstSector != 0 && UsbStorageReadBytes(usbDrive, address, sizeof(boot), boot) == 0 &&
            openVolume(usbDrive, address, (const FATBootSector *)boot, volume)) {
            return true;
        }
    }
    return false;
}

static bool readTableByte(FATVolume *volume, const uint32_t offset, unsigned char *value) {
    const uint32_t start = offset - offset % FAT_TABLE_CACHE_SIZE;

    if (start != volume->cacheOffset) {
        const uint32_t length = (volume->tableSize - start < FAT_TABLE_CACHE_SIZE) ? volume->tableSize - start : FAT_TABLE_CACHE_SIZE;

        volume->cacheOffset   = FAT_NO_CACHE;
        if (UsbStorageReadBytes(volume->usbDrive, volume->tableAddress + start, length, volume->cache) != 0) {
            return false;
        }
        volume->cacheOffset = start;
    }
    *value = volume->cache[offset - start];
    return true;
}

static bool isCluster(const FATVolume *volume, const uint32_t cluster) {
    return cluster >= FAT_FIRST_CLUSTER && cluster - FAT_FIRST_CLUSTER < volume->clusterCount;
}

// next isn't a valid cluster at the end of the chain, or if the chain is damaged.
static bool getNextCluster(FATVolume *volume, const uint32_t cluster, uint32_t *next) {
    const uint32_t offset   = cluster * (volume->entryBits / 4) / 2; // 12-bit entries can cross anything
    unsigned char  bytes[4] = {0};

    for (int i = 0; i < (volume->entryBits + 7) / 8; i++) {
        if (readTableByte(volume, offset + i, &bytes[i]) == false) {
            return false;
        }
    }

    *next = bytes[0] | bytes[1] << 8 | bytes[2] << 16 | (uint32_t)(bytes[3] & 0x0F) << 24; // The highest 4 bits aren't used
    if (volume->entryBits == 12) {
        *next = (cluster & 1) ? *next >> 4 : *next & 0xFFF;
    }
    return true;
}

static uint64_t clusterAddress(const FATVolume *volume, const uint32_t cluster) {
    return volume->cluster2Address + (uint64_t)(cluster - FAT_FIRST_CLUSTER) * volume->clusterSize;
}

static unsigned char shortNameChecksum(const unsigned char *name) {
    unsigned char sum = 0;

    for (int i = 0; i < 11; i++) {
        sum = (sum >> 1 | sum << 7) + name[i];
    }
    return sum;
}

static void addLongNamePart(LongName *longName, const FATLongNameEntry *entry) {
    unsigned char order = entry->order;
    uint16_t      characters[FAT_LONG_NAME_CHARS];

    if (order & FAT_LONG_NAME_LAST) {
        order &= ~FAT_LONG_NAME_LAST;
        memset(longName, 0, sizeof(*longName));
        longName->next     = order;
        longName->checksum = entry->checksum;
        longName->isValid  = order != 0;
    }
    if (longName->isValid == false || longName->next == 0 || order != longName->next || entry->checksum != longName->checksum) {
        longName->isValid = false;
        return;
    }
    longName->next--;

    memcpy(&characters[0], entry->name1, sizeof(entry->name1));
    memcpy(&characters[5], entry->name2, sizeof(entry->name2));
    memcpy(&characters[11], entry->name3, sizeof(entry->name3));
    for (int i = 0; i < FAT_LONG_NAME_CHARS && characters[i] != 0; i++) {
        const unsigned int position = longName->next * FAT_LONG_NAME_CHARS + i;

        if (position < DIRENTRY_NAME_MAX) {
            longName->name[position] = characters[i] > 0xFF ? '?' : characters[i];
        }
    }
}

static char *addShortNamePart(char *name, const unsigned char *part, int length, const bool isLowerCase) {
    while (length > 0 && part[length - 1] == ' ') {
        length--;
    }
    for (int i = 0; i < length; i++) {
        const unsigned char character = part[i];

        *name++                       = (character >= 0x80 || character == FAT_NAME_E5) ? '?' : (isLowerCase && character >= 'A' && character <= 'Z') ? character + 'a' - 'A'
                                                                                                                                                      : character;
    }
    return name;
}

static void copyShortName(char *name, const FATDirEntry *entry) {
    char *end = addShortNamePart(name, entry->name, 8, entry->nameCase & FAT_CASE_LOWER_NAME);

    if (entry->name[8] != ' ') {
        *end++ = '.';
        end    = addShortNamePart(end, &entry->name[8], 3, entry->nameCase & FAT_CASE_LOWER_EXTENSION);
    }
    *end = '\0';
}

// Returns false for what isn't a file or a folder, or what shouldn't be shown.
static bool convertEntry(const FATVolume *volume, const FATDirEntry *entry, LongName *longName, DirEntry *result) {
    bool hasLongName;

    if (entry->name[0] == FAT_NAME_DELETED) {
        longName->isValid = false;
        return false;
    }
    if ((entry->attributes & FAT_ATTR_MASK) == FAT_ATTR_LONG_NAME) {
        addLongNamePart(longName, (const FATLongNameEntry *)entry);
        return false;
    }

    // Long names are left behind by what doesn't know about them.
    hasLongName       = longName->isValid && longName->next == 0 && longName->checksum == shortNameChecksum(entry->name) && longName->name[0] != '\0';
    longName->isValid = false;

    // Hidden ones are left by Windows and macOS on every drive. The folder itself and its parent start with a dot.
    if ((entry->attributes & (FAT_ATTR_LABEL | FAT_ATTR_HIDDEN)) || entry->name[0] == '.') {
        return false;
    }

    memset(result, 0, sizeof(*result));
    if (hasLongName) {
        strcpy(result->name, longName->name);
    } else {
        copyShortName(result->name, entry);
    }
    result->isDirectory = (entry->attributes & FAT_ATTR_DIRECTORY) != 0;
    result->start       = entry->firstCluster;
    if (volume->entryBits == 32) {
        result->start |= (uint32_t)entry->firstClusterHigh << 16;
    }
    result->size = result->isDirectory ? 0 : entry->size;
    return true;
}

// List the files and folders of a folder, in the order they are on disk. Returns how many, or -1 if it can't be read.
int FATReadDir(FATVolume *volume, const DirEntry *folder, DirEntry *entries, int maxEntries) {
    const bool     isFixedRoot = folder->start == 0 && volume->entryBits != 32;
    const uint32_t partSize    = isFixedRoot ? volume->rootSize : volume->clusterSize;
    unsigned char *buffer      = malloc(FAT_READ_SIZE);
    uint32_t       cluster     = folder->start;
    int            count       = 0;
    LongName       longName;

    if (buffer == NULL) {
        return -1;
    }
    if (isFixedRoot == false && isCluster(volume, cluster) == false) {
        free(buffer);
        return -1;
    }
    memset(&longName, 0, sizeof(longName));

    // The limit also stops on a chain that loops.
    for (uint32_t seen = 0; seen < FAT_MAX_FOLDER_SIZE; seen += partSize) {
        const uint64_t address = isFixedRoot ? volume->rootAddress : clusterAddress(volume, cluster);

        for (uint32_t offset = 0; offset < partSize; offset += FAT_READ_SIZE) {
            const uint32_t length = (partSize - offset < FAT_READ_SIZE) ? partSize - offset : FAT_READ_SIZE;

            if (UsbStorageReadBytes(volume->usbDrive, address + offset, length, buffer) != 0) {
                free(buffer);
                return -1;
            }

            for (uint32_t i = 0; i < length; i += sizeof(FATDirEntry)) {
                const FATDirEntry *entry = (const FATDirEntry *)&buffer[i];

                if (entry->name[0] == FAT_NAME_END || count >= maxEntries) {
                    free(buffer);
                    return count;
                }
                if (convertEntry(volume, entry, &longName, &entries[count])) {
                    count++;
                }
            }
        }

        if (isFixedRoot) {
            break;
        }
        if (getNextCluster(volume, cluster, &cluster) == false) {
            free(buffer);
            return -1;
        }
        if (isCluster(volume, cluster) == false) {
            break;
        }
    }

    free(buffer);
    return count;
}

// Read a whole file. buffer must be able to hold file->size bytes.
bool FATReadFile(FATVolume *volume, const DirEntry *file, unsigned char *buffer) {
    uint32_t remaining = file->size;
    uint32_t cluster   = file->start;

    while (remaining > 0) {
        const uint32_t first = cluster;
        uint32_t       next = cluster, length = 0;

        // Clusters can be as small as a sector. Read the ones that follow each other at once.
        do {
            cluster = next;
            if (isCluster(volume, cluster) == false) {
                return false; // The file is longer than its chain
            }
            length += (remaining - length < volume->clusterSize) ? remaining - length : volume->clusterSize;
            if (length < remaining && getNextCluster(volume, cluster, &next) == false) {
                return false;
            }
        } while (length < remaining && next == cluster + 1);

        // Never report a partially read file as good, it could end up in flash.
        if (UsbStorageReadBytes(volume->usbDrive, clusterAddress(volume, first), length, buffer) != 0) {
            return false;
        }
        buffer += length;
        remaining -= length;
        cluster = next;
    }
    return true;
}
