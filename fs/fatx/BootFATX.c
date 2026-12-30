// SPDX-License-Identifier: GPL-2.0-only

// Functions for processing FATX partitions
// (c) 2001 Andrew de Quincey

#include "BootFATX.h"
#include "BootIde.h"
#include "BootVideo.h"
#include "lib/misc/print.h"
#include "sortHelpers.h"
#include "statusMessages.h"
#include "stdlib.h"
#include "string.h"

#define CHAINMAP_CACHE_SECTORS 64
#define MAX_WRITE_SECTORS      256 // In one command

// Chain map entries. The end marker is cut to 16 bits on small partitions.
#define FATX_CHAINMAP_FREE 0
#define FATX_CHAINMAP_END  0xffffffff

// FilenameLength of a deleted file
#define FATX_DELETED_ENTRY 0xE5

// In KB. The size of the partition is in sectors.
uint32_t CalculateClusterSize(const uint64_t lba_size) {
    uint32_t clusterSize = 16;
    uint64_t compare     = 0x20000000;
    while (lba_size > compare) {
        compare     = compare * 2;
        clusterSize = clusterSize * 2;
    }
    return clusterSize;
}

// The same as what the Xbox kernel does. Entry 0 isn't a cluster, but it's counted too.
static uint32_t chainMapEntrySize(const uint32_t clusterCount) {
    return clusterCount + 1 < 0xfff0 ? 2 : 4;
}

// In bytes
static uint32_t chainMapTableSize(const uint32_t clusterCount) {
    const uint32_t size = (clusterCount + 1) * chainMapEntrySize(clusterCount);

    return (size + FATX_CHAINTABLE_BLOCKSIZE - 1) & ~(FATX_CHAINTABLE_BLOCKSIZE - 1);
}

static bool isCluster(const FATXPartition* partition, const uint32_t clusterId) {
    return clusterId >= FATX_ROOT_FAT_CLUSTER && clusterId <= partition->clusterCount;
}

// In bytes, from the start of the partition
static uint64_t clusterOffset(const FATXPartition* partition, const uint32_t clusterId) {
    return partition->cluster1Address + (uint64_t)(clusterId - 1) * partition->clusterSize;
}

// offset is in bytes from the start of the partition, a multiple of 512
static bool readPartition(const FATXPartition* partition, const uint64_t offset, void* buffer, const uint32_t length) {
    if (partition->nDriveIndex >= FATX_FIRST_USB_DRIVE) {
        return UsbStorageReadBytes(partition->nDriveIndex - FATX_FIRST_USB_DRIVE, partition->partitionStart * 512 + offset, length, buffer) == 0;
    }

    const uint64_t sector = partition->partitionStart + offset / 512;
    const uint32_t count  = length / 512;
    const uint32_t rest   = length % 512; // The end of a file

    if (BootIdeReadMultiple(partition->nDriveIndex, buffer, sector, count)) {
        return false;
    }
    if (rest != 0 && BootIdeReadSector(partition->nDriveIndex, (uint8_t*)buffer + count * 512, sector + count, 0, rest)) {
        printk("Unable to read sector %u\n", (uint32_t)(sector + count));
        return false;
    }
    return true;
}

static bool saveChainMap(FATXPartition* partition);

static bool readToChainMapCache(FATXPartition* partition, const uint32_t sector, const uint32_t count) {
    partition->chainMapSectorCount = 0;
    if (readPartition(partition, FATX_PARTITION_HEADERSIZE + (uint64_t)sector * 512, partition->chainMapCache, count * 512) == false) {
        return false;
    }
    partition->chainMapSector      = sector;
    partition->chainMapSectorCount = count;
    return true;
}

// Many at once: a sector only has 128 or 256 clusters, one by one takes long for big files.
static bool loadChainMapSector(FATXPartition* partition, const uint32_t sector) {
    const uint32_t tableSectors = (partition->cluster1Address - FATX_PARTITION_HEADERSIZE) / 512;
    const uint32_t first        = sector - sector % CHAINMAP_CACHE_SECTORS;
    const uint32_t left         = tableSectors - first;
    const uint32_t count        = left < CHAINMAP_CACHE_SECTORS ? left : CHAINMAP_CACHE_SECTORS;

    if (sector >= partition->chainMapSector && sector < partition->chainMapSector + partition->chainMapSectorCount) {
        return true;
    }
    if (saveChainMap(partition) == false) {
        return false;
    }
    // If another one of them is bad, this one may still be fine
    return readToChainMapCache(partition, first, count) || readToChainMapCache(partition, sector, 1);
}

// The entry has to be in chainMapCache
static void* cachedChainMapEntry(const FATXPartition* partition, const uint32_t clusterId) {
    return &partition->chainMapCache[clusterId * partition->chainMapEntrySize - partition->chainMapSector * 512];
}

// Read the chain map entry of a cluster, without checking it. It's in chainMapCache afterwards.
static bool readRawChainMapEntry(FATXPartition* partition, const uint32_t clusterId, uint32_t* entry) {
    if (isCluster(partition, clusterId) == false || loadChainMapSector(partition, clusterId * partition->chainMapEntrySize / 512) == false) {
        return false;
    }

    if (partition->chainMapEntrySize == 2) {
        *entry = *(uint16_t*)cachedChainMapEntry(partition, clusterId);
    } else {
        *entry = *(uint32_t*)cachedChainMapEntry(partition, clusterId);
    }

    return true;
}

// Find the cluster that comes after this one. next is -1 at the end of the chain, or if the entry isn't valid.
static bool readChainMapEntry(FATXPartition* partition, const uint32_t clusterId, int* next) {
    uint32_t entry;

    *next = -1;

    if (readRawChainMapEntry(partition, clusterId, &entry) == false) {
        return false;
    }

    // Anything else is an end of chain marker, or a damaged chain.
    if (isCluster(partition, entry)) {
        *next = entry;
    }

    return true;
}

// Opening partitions

// The cluster size in the header is in sectors of the drive, everything else here uses 512-byte sectors.
static FATXPartition* openPartition(const uint8_t driveId, uint64_t partitionOffset, uint64_t partitionSize, uint32_t sectorSize) {
    FATXPartition   partition = {.nDriveIndex = driveId, .partitionStart = partitionOffset, .partitionSize = partitionSize};
    FATXPartition*  result;
    PARTITIONHEADER header;
    uint64_t        clusterCount;

    if (readPartition(&partition, 0, &header, sizeof(header)) == false || header.magic != FATX_PARTITION_MAGIC) {
        return NULL;
    }

    // Cluster size is a power of 2. It goes from 16KB up to 512KB on huge partitions.
    if (header.clusterSize == 0 || header.clusterSize > 1024 || (header.clusterSize & (header.clusterSize - 1))) {
        return NULL;
    }
    // The Xbox kernel doesn't accept clusters smaller than 4KB. This is the content of a drive with 4KB sectors, a
    // memory unit for example, on a drive that has smaller ones.
    if (driveId >= FATX_FIRST_USB_DRIVE && header.clusterSize * sectorSize < 4096) {
        sectorSize           = 4096;
        partition.isReadOnly = true;
    }
    partition.clusterSize = header.clusterSize * sectorSize;
    if (partition.clusterSize > 1024 * 512) {
        return NULL;
    }
    clusterCount = partitionSize / partition.clusterSize;
    if (clusterCount == 0 || clusterCount > 0x0ffffff0) {
        return NULL;
    }

    partition.clusterCount      = clusterCount;
    partition.chainMapEntrySize = chainMapEntrySize(clusterCount);
    partition.cluster1Address   = FATX_PARTITION_HEADERSIZE + chainMapTableSize(clusterCount);

    partition.chainMapCache     = malloc(CHAINMAP_CACHE_SECTORS * 512);
    result                      = malloc(sizeof(partition));
    if (partition.chainMapCache == NULL || result == NULL) {
        free(partition.chainMapCache);
        free(result);
        return NULL;
    }
    memcpy(result, &partition, sizeof(partition));
    return result;
}

FATXPartition* OpenFATXPartition(const uint8_t driveId, uint64_t partitionOffset, uint64_t partitionSize) {
    return openPartition(driveId, partitionOffset, partitionSize, 512);
}

// Memory units don't have a partition table, FATX starts with the first sector.
FATXPartition* FATXOpenUSBDrive(const uint32_t usbDrive, const USB_STORAGE_INFO* info) {
    return openPartition(FATX_FIRST_USB_DRIVE + usbDrive, 0, info->sectorCount * info->sectorSize, info->sectorSize);
}

void CloseFATXPartition(FATXPartition* partition) {
    if (partition != NULL) {
        free(partition->chainMapCache);
    }
    free(partition);
}

// Reading folders

static bool isEndOfFolder(const FATXDIRINFO* info) {
    return info->FilenameLength == 0xff || info->FilenameLength == 0;
}

static void copyEntry(DirEntry* result, const FATXDIRINFO* info) {
    memset(result, 0, sizeof(*result));
    memcpy(result->name, info->Filename, info->FilenameLength);
    result->isDirectory = (info->Attrib & FATX_FILEATTR_DIRECTORY) != 0;
    result->start       = info->FirstCluster;
    result->size        = info->FileSize;
    result->date        = info->UpdateDate;
    result->time        = info->UpdateTime;
}

// List the files and folders of a folder, in the order they are on disk. Returns how many, or -1 if it can't be read.
int FATXReadDir(FATXPartition* partition, uint32_t clusterId, DirEntry* entries, int maxEntries) {
    const int    entriesPerCluster = partition->clusterSize / FATX_DIRECTORYENTRY_SIZE;
    FATXDIRINFO* cluster           = malloc(partition->clusterSize);
    int          count             = 0;
    int          nextClusterId     = clusterId;

    if (cluster == NULL) {
        return -1;
    }

    // A folder can't have more than FATX_MAX_FILES_FOLDER entries. Also stops on a chain that loops.
    for (int seen = 0; nextClusterId != -1 && seen < FATX_MAX_FILES_FOLDER; seen += entriesPerCluster) {
        if (isCluster(partition, nextClusterId) == false ||
            readPartition(partition, clusterOffset(partition, nextClusterId), cluster, partition->clusterSize) == false) {
            free(cluster);
            return -1;
        }

        for (int i = 0; i < entriesPerCluster; i++) {
            if (isEndOfFolder(&cluster[i]) || count >= maxEntries) {
                free(cluster);
                return count;
            }

            // Skips deleted files too, their size is 0xE5.
            if (cluster[i].FilenameLength <= FATX_FILENAME_MAX) {
                copyEntry(&entries[count++], &cluster[i]);
            }
        }

        if (readChainMapEntry(partition, nextClusterId, &nextClusterId) == false) {
            free(cluster);
            return -1;
        }
    }

    free(cluster);
    return count;
}

// Last cluster that is entirely inside the partition. clusterCount doesn't leave out the header and the chain map, so
// the last few clusters it counts are past the end.
static uint32_t lastUsableCluster(const FATXPartition* partition) {
    if (partition->partitionSize <= partition->cluster1Address) {
        return 0;
    }
    return (partition->partitionSize - partition->cluster1Address) / partition->clusterSize;
}

typedef struct {
    bool        found; // There's an entry of that name: entry and entryOffset are set
    FATXDIRINFO entry;
    uint64_t    entryOffset;
    uint64_t    freeOffset;  // Where a new entry can go, 0 if the folder is full
    bool        freeIsEnd;   // The free entry is the one that ends the folder
    uint32_t    lastCluster; // Of the folder
} FolderSearch;

// Names aren't case sensitive
static bool hasName(const FATXDIRINFO* info, const char* name) {
    return info->FilenameLength <= FATX_FILENAME_MAX && info->FilenameLength == strlen(name) &&
           _strncasecmp(info->Filename, name, info->FilenameLength) == 0;
}

// Look for a name in a folder, and for room for a new entry. Returns false if the folder can't be read.
static bool searchFolder(FATXPartition* partition, const int folderCluster, const char* name, FolderSearch* search) {
    uint8_t sector[512];
    int     clusterId = folderCluster;

    memset(search, 0, sizeof(FolderSearch));

    for (uint32_t seen = 0; clusterId != -1; seen += partition->clusterSize / FATX_DIRECTORYENTRY_SIZE) {
        if (seen >= FATX_MAX_FILES_FOLDER || clusterId < FATX_ROOT_FAT_CLUSTER || clusterId > lastUsableCluster(partition)) {
            return false; // The chain loops or is damaged
        }
        search->lastCluster = clusterId;

        for (uint32_t i = 0; i < partition->clusterSize; i += FATX_DIRECTORYENTRY_SIZE) {
            const uint64_t     offset = clusterOffset(partition, clusterId) + i;
            const FATXDIRINFO* info   = (const FATXDIRINFO*)&sector[i % 512];

            if (i % 512 == 0 && readPartition(partition, offset, sector, 512) == false) {
                return false;
            }

            if (isEndOfFolder(info)) {
                if (search->freeOffset == 0) {
                    search->freeOffset = offset;
                    search->freeIsEnd  = true;
                }
                return true;
            }

            if (info->FilenameLength == FATX_DELETED_ENTRY) {
                if (search->freeOffset == 0) {
                    search->freeOffset = offset;
                }
            } else if (hasName(info, name)) {
                search->found       = true;
                search->entryOffset = offset;
                memcpy(&search->entry, info, sizeof(FATXDIRINFO));
                return true;
            }
        }

        if (readChainMapEntry(partition, clusterId, &clusterId) == false) {
            return false;
        }
    }
    return true;
}

int FATXFind(FATXPartition* partition, int folderCluster, const char* name, DirEntry* result) {
    FolderSearch search;

    memset(result, 0, sizeof(*result));
    if (searchFolder(partition, folderCluster, name, &search) == false) {
        return -1;
    }
    if (search.found) {
        copyEntry(result, &search.entry);
    }
    return search.found;
}

static bool isSeparator(const char character) {
    return character == '\\' || character == '/';
}

bool FATXFindFile(FATXPartition* partition, const char* path, int folderCluster, FATXFILEINFO* fileinfo) {
    while (isSeparator(*path)) {
        path++;
    }

    // One folder at a time, then the file
    while (true) {
        char     name[FATX_FILENAME_MAX + 1];
        uint32_t length = 0;
        bool     isFolder;
        DirEntry entry;

        while (path[length] != '\0' && isSeparator(path[length]) == false) {
            length++;
        }
        if (length > FATX_FILENAME_MAX) {
            return false;
        }
        memcpy(name, path, length);
        name[length] = '\0';
        isFolder     = path[length] != '\0';

        if (FATXFind(partition, folderCluster, name, &entry) != 1 || entry.isDirectory != isFolder) {
            return false;
        }
        if (isFolder == false) {
            fileinfo->clusterId = entry.start;
            fileinfo->fileSize  = entry.size;
            return true;
        }
        folderCluster = entry.start;
        path += length + 1;
    }
}

// Reading files

bool FATXReadNext(FATXPartition* partition, const DirEntry* file, FilePosition* position, uint8_t* buffer, uint32_t length) {
    if (length > file->size - position->offset) {
        return false;
    }
    while (length > 0) {
        const uint32_t inCluster = position->offset % partition->clusterSize;
        const uint32_t part      = length < partition->clusterSize - inCluster ? length : partition->clusterSize - inCluster;
        int            next      = position->cluster;

        if (position->offset == 0) {
            next = file->start;
        } else if (inCluster == 0 && readChainMapEntry(partition, position->cluster, &next) == false) {
            return false;
        }
        if (isCluster(partition, next) == false || readPartition(partition, clusterOffset(partition, next) + inCluster, buffer, part) == false) {
            return false;
        }
        position->cluster = next;
        position->offset += part;
        buffer += part;
        length -= part;
    }
    return true;
}

bool FATXSeek(FATXPartition* partition, const DirEntry* file, FilePosition* position, uint32_t offset) {
    int clusterId = file->start;

    memset(position, 0, sizeof(*position));
    if (offset > file->size) {
        return false;
    }
    if (offset == 0) {
        return true;
    }
    // Up to the one of the byte before
    for (uint32_t i = (offset - 1) / partition->clusterSize; i > 0; i--) {
        if (readChainMapEntry(partition, clusterId, &clusterId) == false || isCluster(partition, clusterId) == false) {
            return false;
        }
    }
    position->cluster = clusterId;
    position->offset  = offset;
    return true;
}

bool LoadFATXFile(FATXPartition* partition, const char* path, FATXFILEINFO* fileinfo) {
    DirEntry     file     = {0};
    FilePosition position = {0};

    if (partition == NULL || FATXFindFile(partition, path, FATX_ROOT_FAT_CLUSTER, fileinfo) == false) {
        return false;
    }

    fileinfo->buffer = malloc(fileinfo->fileSize);
    if (fileinfo->buffer == NULL) {
        return false;
    }
    file.start = fileinfo->clusterId;
    file.size  = fileinfo->fileSize;
    if (FATXReadNext(partition, &file, &position, fileinfo->buffer, fileinfo->fileSize) == false) {
        free(fileinfo->buffer);
        return false;
    }
    return true;
}

// Writing files. Ported from XBpartitioner's FatxWriter.
//
// Every change reaches the disk in an order that a power cut can't break: a file's data, then its chain map entries,
// then its folder entry. At worst, some clusters are marked as used without belonging to a file.
//
// Changes of the chain map stay in chainMapCache until another part of it is needed, or until flushPartition(). Writing
// them for each cluster would be slow.

// offset is in bytes from the start of the partition. It's a multiple of 512, and length too.
static bool writePartition(const FATXPartition* partition, const uint64_t offset, const uint8_t* data, const uint32_t length) {
    if (offset + length > partition->partitionSize) {
        return false;
    }
    if (partition->nDriveIndex >= FATX_FIRST_USB_DRIVE) {
        return UsbStorageWriteBytes(partition->nDriveIndex - FATX_FIRST_USB_DRIVE, partition->partitionStart * 512 + offset, length, data) == 0;
    }
    for (uint32_t i = 0; i < length; i += MAX_WRITE_SECTORS * 512) {
        const uint32_t remaining = (length - i) / 512;
        const uint32_t count     = remaining < MAX_WRITE_SECTORS ? remaining : MAX_WRITE_SECTORS;

        if (BootIdeWriteMultiple(partition->nDriveIndex, &data[i], partition->partitionStart + (offset + i) / 512, count, DEFAULT_WRITE_RETRY)) {
            return false;
        }
    }
    return true;
}

// If it fails, the changes are kept to try again later. Other files that are being written may have made some of them.
static bool saveChainMap(FATXPartition* partition) {
    if (partition->isChainMapChanged) {
        const uint32_t first = partition->firstChangedSector;
        const uint32_t count = partition->lastChangedSector + 1 - first;

        if (writePartition(partition, FATX_PARTITION_HEADERSIZE + (uint64_t)first * 512,
                           &partition->chainMapCache[(first - partition->chainMapSector) * 512], count * 512) == false) {
            return false;
        }
        partition->isChainMapChanged = false;
    }
    return true;
}

static bool flushPartition(FATXPartition* partition) {
    if (saveChainMap(partition) == false) {
        return false;
    }
    if (partition->nDriveIndex >= FATX_FIRST_USB_DRIVE) {
        return UsbStorageFlush(partition->nDriveIndex - FATX_FIRST_USB_DRIVE) == 0;
    }
    return BootIdeFlushCache(partition->nDriveIndex) == 0;
}

static bool setChainMapEntry(FATXPartition* partition, const uint32_t clusterId, const uint32_t entry) {
    const uint32_t sector = clusterId * partition->chainMapEntrySize / 512;
    uint32_t       oldEntry;

    // Also loads it in the cache.
    if (readRawChainMapEntry(partition, clusterId, &oldEntry) == false) {
        return false;
    }

    if (partition->chainMapEntrySize == 2) {
        *(uint16_t*)cachedChainMapEntry(partition, clusterId) = entry;
    } else {
        *(uint32_t*)cachedChainMapEntry(partition, clusterId) = entry;
    }

    if (partition->isChainMapChanged == false || sector < partition->firstChangedSector) {
        partition->firstChangedSector = sector;
    }
    if (partition->isChainMapChanged == false || sector > partition->lastChangedSector) {
        partition->lastChangedSector = sector;
    }
    partition->isChainMapChanged = true;
    if (clusterId <= partition->countedUntil) {
        partition->freeCount += (entry == FATX_CHAINMAP_FREE) - (oldEntry == FATX_CHAINMAP_FREE);
    }
    if (entry == FATX_CHAINMAP_FREE && clusterId <= partition->noFreeUntil) {
        partition->noFreeUntil = clusterId - 1;
    }
    return true;
}

// Find a free cluster after the given one. Returns 0 if there is none.
static uint32_t findFreeCluster(FATXPartition* partition, const uint32_t after) {
    const uint32_t last    = lastUsableCluster(partition);
    const bool     isFirst = after <= partition->noFreeUntil;
    uint32_t       entry;

    for (uint32_t clusterId = (isFirst ? partition->noFreeUntil : after) + 1; clusterId <= last; clusterId++) {
        if (readRawChainMapEntry(partition, clusterId, &entry) == false) {
            return 0;
        }
        if (entry == FATX_CHAINMAP_FREE) {
            if (isFirst) {
                partition->noFreeUntil = clusterId - 1;
            }
            return clusterId;
        }
    }
    return 0;
}

#define COUNT_SECTORS 256 // At once. One by one takes long, it's several MB on big partitions.

// Up to COUNT_SECTORS sectors of the chain map
static bool readChainMapSectors(const FATXPartition* partition, const uint32_t sector, const uint32_t count, uint8_t* buffer) {
    if (readPartition(partition, FATX_PARTITION_HEADERSIZE + (uint64_t)sector * 512, buffer, count * 512) == false) {
        return false;
    }
    for (uint32_t i = 0; i < partition->chainMapSectorCount; i++) { // The cache may have changes that aren't on the disk yet
        const uint32_t cachedSector = partition->chainMapSector + i;

        if (cachedSector >= sector && cachedSector < sector + count) {
            memcpy(&buffer[(cachedSector - sector) * 512], &partition->chainMapCache[i * 512], 512);
        }
    }
    return true;
}

// Counts the clusters after countedUntil that are in the next sectors. buffer has room for COUNT_SECTORS, or for maxSectors if that's less.
static bool countFreeClusters(FATXPartition* partition, const uint32_t maxSectors, uint8_t* buffer) {
    const uint32_t entriesPerSector = 512 / partition->chainMapEntrySize;
    const uint32_t last             = lastUsableCluster(partition);
    uint32_t       left             = maxSectors;

    while (left > 0 && partition->countedUntil < last) {
        const uint32_t sector       = (partition->countedUntil + 1) / entriesPerSector;
        const uint32_t firstCluster = sector * entriesPerSector; // Of the buffer
        uint32_t       count        = last / entriesPerSector + 1 - sector;

        if (count > left) {
            count = left;
        }
        if (count > COUNT_SECTORS) {
            count = COUNT_SECTORS;
        }
        if (readChainMapSectors(partition, sector, count, buffer) == false) {
            return false;
        }
        for (uint32_t i = partition->countedUntil + 1 - firstCluster; i < count * entriesPerSector && firstCluster + i <= last; i++) {
            const uint32_t entry = partition->chainMapEntrySize == 2 ? ((uint16_t*)buffer)[i] : ((uint32_t*)buffer)[i];

            partition->freeCount += entry == FATX_CHAINMAP_FREE;
            partition->countedUntil++;
        }
        left -= count;
    }
    return true;
}

int FATXGetFreeSpace(FATXPartition* partition, const uint32_t maxLength, uint64_t* size) {
    const uint32_t last       = lastUsableCluster(partition);
    const uint32_t maxSectors = maxLength / 512;

    if (partition->isReadOnly) {
        return -1;
    }
    if (partition->countedUntil < last && maxSectors > 0) {
        uint8_t*   buffer = malloc((maxSectors < COUNT_SECTORS ? maxSectors : COUNT_SECTORS) * 512);
        const bool isRead = buffer != NULL && countFreeClusters(partition, maxSectors, buffer);

        free(buffer);
        if (isRead == false) {
            return -1;
        }
    }
    if (partition->countedUntil < last) {
        return 0;
    }
    *size = (uint64_t)partition->freeCount * partition->clusterSize;
    return 1;
}

static void freeClusterChain(FATXPartition* partition, const uint32_t firstCluster) {
    int clusterId = firstCluster;
    int next;

    // The entry is free once it was visited, so a chain that loops ends too.
    while (clusterId != -1 && readChainMapEntry(partition, clusterId, &next) && setChainMapEntry(partition, clusterId, FATX_CHAINMAP_FREE)) {
        clusterId = next;
    }
}

// The entries have to be in the same sector, so they are written whole or not at all.
static bool writeFolderEntries(FATXPartition* partition, const uint64_t offset, const void* entries, const int count) {
    uint8_t sector[512];

    // The chain map goes first. If that fails, the entry isn't changed.
    if (saveChainMap(partition) == false || readPartition(partition, offset - offset % 512, sector, 512) == false) {
        return false;
    }
    memcpy(&sector[offset % 512], entries, count * FATX_DIRECTORYENTRY_SIZE);
    return writePartition(partition, offset - offset % 512, sector, 512) && flushPartition(partition);
}

static bool writeFolderEntry(FATXPartition* partition, const uint64_t offset, const void* entry) {
    return writeFolderEntries(partition, offset, entry, 1);
}

// Get a cluster for a folder, without entries in it. Returns 0 if it fails.
static uint32_t makeFolderCluster(FATXPartition* partition) {
    const uint32_t clusterId = findFreeCluster(partition, 0);
    uint8_t*       cluster;
    bool           written;

    if (clusterId == 0) {
        return 0;
    }

    cluster = malloc(partition->clusterSize);
    if (cluster == NULL) {
        return 0;
    }
    memset(cluster, 0xff, partition->clusterSize);
    written = writePartition(partition, clusterOffset(partition, clusterId), cluster, partition->clusterSize);
    free(cluster);

    if (written == false || flushPartition(partition) == false || setChainMapEntry(partition, clusterId, FATX_CHAINMAP_END) == false) {
        return 0;
    }
    if (flushPartition(partition) == false) {
        setChainMapEntry(partition, clusterId, FATX_CHAINMAP_FREE); // Nothing uses it
        return 0;
    }
    return clusterId;
}

static bool addFolderEntry(FATXPartition* partition, const FolderSearch* search, const void* entry) {
    uint8_t  entries[2 * FATX_DIRECTORYENTRY_SIZE]; // The new one, and the end of the folder
    uint64_t offset     = search->freeOffset;
    uint32_t newCluster = 0;

    if (offset == 0) {
        // The folder is full, give it one more cluster.
        newCluster = makeFolderCluster(partition);
        if (newCluster == 0) {
            return false;
        }
        if (setChainMapEntry(partition, search->lastCluster, newCluster) == false || flushPartition(partition) == false) {
            return false;
        }
        offset = clusterOffset(partition, newCluster);
    } else if (search->freeIsEnd && (offset + FATX_DIRECTORYENTRY_SIZE - partition->cluster1Address) % partition->clusterSize != 0) {
        // The next entry ends the folder now. What's in there may be old data.
        memcpy(entries, entry, FATX_DIRECTORYENTRY_SIZE);
        memset(&entries[FATX_DIRECTORYENTRY_SIZE], 0xff, FATX_DIRECTORYENTRY_SIZE);
        if ((offset + FATX_DIRECTORYENTRY_SIZE) % 512 != 0) {
            return writeFolderEntries(partition, offset, entries, 2);
        }
        if (writeFolderEntry(partition, offset + FATX_DIRECTORYENTRY_SIZE, &entries[FATX_DIRECTORYENTRY_SIZE]) == false) {
            return false;
        }
    }

    return writeFolderEntry(partition, offset, entry);
}

// The same as searchFolder(), before writing to the folder. If it has no chain map entry, the chain map isn't where we
// think it is, or it's damaged.
static bool searchFolderToWrite(FATXPartition* partition, const int folderCluster, const char* name, FolderSearch* search) {
    uint32_t mapEntry;

    return readRawChainMapEntry(partition, folderCluster, &mapEntry) && mapEntry != FATX_CHAINMAP_FREE && searchFolder(partition, folderCluster, name, search);
}

static bool canWrite(const FATXPartition* partition) {
    if (partition->isReadOnly) {
        return false;
    }
    // The Xbox kernel uses 4 byte chain map entries from 0xfff0 entries, OpenFATXPartition a bit later. Don't write in between.
    return partition->chainMapEntrySize != 2 || partition->clusterCount + 1 < 0xfff0;
}

static bool canWriteName(const FATXPartition* partition, const char* name) {
    const int length = strlen(name);

    // The Xbox kernel doesn't accept these.
    for (int i = 0; i < length; i++) {
        if ((uint8_t)name[i] < ' ' || strchr("\"*+,/:;<=>?\\|", name[i]) != NULL) {
            return false;
        }
    }
    return canWrite(partition) && length >= 1 && length <= FATX_FILENAME_MAX && strcmp(name, ".") != 0 && strcmp(name, "..") != 0;
}

// The entry of a folder
static void initEntry(FATXDIRINFO* entry, const char* name, const uint32_t cluster) {
    memset(entry, 0xff, sizeof(*entry));
    entry->FilenameLength = strlen(name);
    strncpy(entry->Filename, name, FATX_FILENAME_MAX);
    if (entry->FilenameLength < FATX_FILENAME_MAX) {
        entry->Filename[entry->FilenameLength] = 0xff;
    }
    entry->Attrib       = FATX_FILEATTR_DIRECTORY;
    entry->FirstCluster = cluster;
    entry->FileSize     = 0;
    // Always the same date and time
    entry->UpdateTime   = 0x5153;
    entry->CreationTime = 0x5153;
    entry->AccessTime   = 0x5153;
    entry->UpdateDate   = 0x0442;
    entry->CreationDate = 0x0442;
    entry->AccessDate   = 0x0442;
}

// Create a folder. Returns its first cluster, also if it already exists, or -1 if it fails.
int FATXMakeDir(FATXPartition* partition, int parentCluster, const char* name) {
    FATXDIRINFO  entry;
    FolderSearch search;
    uint32_t     clusterId;

    if (partition == NULL || canWriteName(partition, name) == false || searchFolderToWrite(partition, parentCluster, name, &search) == false) {
        return -1;
    }
    if (search.found) {
        return (search.entry.Attrib & FATX_FILEATTR_DIRECTORY) ? search.entry.FirstCluster : -1;
    }

    clusterId = makeFolderCluster(partition);
    if (clusterId == 0) {
        return -1;
    }

    initEntry(&entry, name, clusterId);
    return addFolderEntry(partition, &search, &entry) ? clusterId : -1;
}

// Write a file's data in free clusters, and chain them. Returns the first cluster, or 0 if it fails.
static uint32_t writeFileData(FATXPartition* partition, const FileSource* source, const uint32_t size) {
    const uint32_t clusterCount = (size - 1) / partition->clusterSize + 1;
    uint8_t*       cluster      = malloc(partition->clusterSize);
    uint32_t       firstCluster = 0;
    uint32_t       clusterId    = 0;

    if (cluster == NULL) {
        return 0;
    }

    // Data first. The clusters are still free, so nothing is lost if it stops here.
    for (uint32_t i = 0; i < clusterCount; i++) {
        const uint32_t remaining = size - i * partition->clusterSize;
        const uint32_t length    = remaining < partition->clusterSize ? remaining : partition->clusterSize;

        clusterId                = findFreeCluster(partition, clusterId); // 0 if the disk is full
        if (i == 0) {
            firstCluster = clusterId;
        }
        memset(&cluster[length], 0, partition->clusterSize - length);
        if (clusterId == 0 || source->read(source->context, cluster, length) == false ||
            writePartition(partition, clusterOffset(partition, clusterId), cluster, partition->clusterSize) == false) {
            free(cluster);
            return 0;
        }
    }
    free(cluster);
    if (flushPartition(partition) == false) {
        return 0;
    }

    // Then the chain. The same clusters are found again, as nothing was allocated since.
    clusterId = firstCluster;
    for (uint32_t i = 0; i < clusterCount; i++) {
        const uint32_t next = (i + 1 < clusterCount) ? findFreeCluster(partition, clusterId) : FATX_CHAINMAP_END;

        if (next == 0 || setChainMapEntry(partition, clusterId, next) == false) {
            freeClusterChain(partition, firstCluster);
            flushPartition(partition);
            return 0;
        }
        clusterId = next;
    }
    if (flushPartition(partition) == false) {
        freeClusterChain(partition, firstCluster);
        flushPartition(partition);
        return 0;
    }
    return firstCluster;
}

// Put a file that's entirely on the disk in its folder. Replaces the old one.
static bool setFileEntry(FATXPartition* partition, const FolderSearch* search, const char* name, const uint32_t firstCluster, const uint32_t size) {
    FATXDIRINFO entry;
    bool        result;

    if (search->found) {
        memcpy(&entry, &search->entry, sizeof(entry));
        entry.FirstCluster = firstCluster;
        entry.FileSize     = size;
        result             = writeFolderEntry(partition, search->entryOffset, &entry);
    } else {
        initEntry(&entry, name, firstCluster);
        entry.Attrib   = 0;
        entry.FileSize = size;
        result         = addFolderEntry(partition, search, &entry);
    }

    // If it failed, the entry may be on the disk or not. Keep the clusters of both versions, lost space is harmless.
    if (result && search->found && search->entry.FirstCluster != 0) {
        freeClusterChain(partition, search->entry.FirstCluster);
        flushPartition(partition);
    }
    return result;
}

// Create a file, or replace its content. The old content stays until the new one is entirely on the disk.
bool FATXWriteFileFrom(FATXPartition* partition, int folderCluster, const char* name, const FileSource* source, uint32_t size) {
    FolderSearch search;
    uint32_t     firstCluster = 0;

    if (partition == NULL || canWriteName(partition, name) == false || searchFolderToWrite(partition, folderCluster, name, &search) == false) {
        return false;
    }
    if (search.found && (search.entry.Attrib & FATX_FILEATTR_DIRECTORY)) {
        return false;
    }

    if (size != 0) { // Empty files don't have a cluster
        firstCluster = writeFileData(partition, source, size);
        if (firstCluster == 0) {
            return false;
        }
    }
    return setFileEntry(partition, &search, name, firstCluster, size);
}

bool FATXWriteFile(FATXPartition* partition, int folderCluster, const char* name, const uint8_t* data, uint32_t size) {
    const FileSource source = {.read = readFromMemory, .context = &data};

    return size != 0 && FATXWriteFileFrom(partition, folderCluster, name, &source, size);
}

// To change the entry of a file or folder that was found before
static bool searchSameEntry(FATXPartition* partition, const int folderCluster, const DirEntry* file, FolderSearch* search) {
    if (canWrite(partition) == false || searchFolderToWrite(partition, folderCluster, file->name, search) == false || search->found == false) {
        return false;
    }
    // Otherwise it's another one of the same name
    return search->entry.FirstCluster == file->start && ((search->entry.Attrib & FATX_FILEATTR_DIRECTORY) != 0) == file->isDirectory;
}

static bool deleteEntry(FATXPartition* partition, FolderSearch* search) {
    search->entry.FilenameLength = FATX_DELETED_ENTRY;
    return writeFolderEntry(partition, search->entryOffset, &search->entry);
}

bool FATXDelete(FATXPartition* partition, int folderCluster, const DirEntry* file) {
    FolderSearch search;
    DirEntry     content;

    if (searchSameEntry(partition, folderCluster, file, &search) == false) {
        return false;
    }
    if (file->isDirectory && (file->start <= FATX_ROOT_FAT_CLUSTER || FATXReadDir(partition, file->start, &content, 1) != 0)) {
        return false;
    }

    if (deleteEntry(partition, &search) == false) {
        return false;
    }
    // It's gone, whatever happens now.
    if (file->start != 0) {
        freeClusterChain(partition, file->start);
        flushPartition(partition);
    }
    return true;
}

static void setEntryName(FATXDIRINFO* entry, const char* name) {
    memset(entry->Filename, 0xff, FATX_FILENAME_MAX);
    entry->FilenameLength = strlen(name);
    memcpy(entry->Filename, name, entry->FilenameLength);
}

bool FATXRename(FATXPartition* partition, int folderCluster, const DirEntry* file, const char* newName) {
    FolderSearch search, existing;

    if (canWriteName(partition, newName) == false || searchSameEntry(partition, folderCluster, file, &search) == false) {
        return false;
    }
    if (searchFolder(partition, folderCluster, newName, &existing) == false || (existing.found && existing.entryOffset != search.entryOffset)) {
        return false; // Only itself can have that name, in upper or lower case
    }
    setEntryName(&search.entry, newName);
    return writeFolderEntry(partition, search.entryOffset, &search.entry);
}

bool FATXMove(FATXPartition* partition, int folderCluster, const DirEntry* file, int newFolderCluster, const char* newName) {
    FolderSearch search, target;
    FATXDIRINFO  entry;

    if (newFolderCluster == folderCluster) {
        return FATXRename(partition, folderCluster, file, newName);
    }
    if (canWriteName(partition, newName) == false || (file->isDirectory && newFolderCluster == file->start) ||
        searchSameEntry(partition, folderCluster, file, &search) == false || searchFolderToWrite(partition, newFolderCluster, newName, &target) == false ||
        target.found) {
        return false;
    }

    // It's in both folders for a moment. The other way around, a power cut would lose the file.
    entry = search.entry;
    setEntryName(&entry, newName);
    if (addFolderEntry(partition, &target, &entry) && deleteEntry(partition, &search)) {
        return true;
    }

    // It has to stay in only one of them: deleting it from one would free the clusters of the other.
    if (searchFolder(partition, newFolderCluster, newName, &target) == false || target.found == false ||
        searchFolder(partition, folderCluster, file->name, &search) == false) {
        return false;
    }
    if (search.found) {
        deleteEntry(partition, &target);
        return false;
    }
    return true; // Only the end of it failed
}

bool FATXSetDate(FATXPartition* partition, int folderCluster, const DirEntry* file, uint16_t date, uint16_t time) {
    FolderSearch search;

    if (searchSameEntry(partition, folderCluster, file, &search) == false) {
        return false;
    }
    search.entry.UpdateDate = date;
    search.entry.UpdateTime = time;
    return writeFolderEntry(partition, search.entryOffset, &search.entry);
}

// Writing a file piece by piece. Unlike writeFileData(), each cluster is marked as used right away: other files may be
// written before this one is finished.

bool FATXStartFile(FATXPartition* partition, int folderCluster, const char* name, FATXNewFile* file) {
    memset(file, 0, sizeof(*file));
    if (partition == NULL || canWriteName(partition, name) == false) {
        return false;
    }
    file->cluster = malloc(partition->clusterSize);
    if (file->cluster == NULL) {
        return false;
    }
    file->partition     = partition;
    file->folderCluster = folderCluster;
    strcpy(file->name, name);
    return true;
}

// The new clusters aren't chained to the old ones until the end. If it stops before that, the file is as it was.
bool FATXContinueFile(FATXPartition* partition, int folderCluster, const DirEntry* existing, FATXNewFile* file) {
    FilePosition end;

    if (existing->isDirectory || FATXStartFile(partition, folderCluster, existing->name, file) == false) {
        return false;
    }
    if (existing->size == 0) {
        return true; // It doesn't have a cluster
    }
    file->clusterUsed = existing->size % partition->clusterSize;
    if (FATXSeek(partition, existing, &end, existing->size) == false || isCluster(partition, end.cluster) == false ||
        (file->clusterUsed != 0 && readPartition(partition, clusterOffset(partition, end.cluster), file->cluster, partition->clusterSize) == false)) {
        FATXCancelFile(file);
        return false;
    }
    file->isInOldCluster  = file->clusterUsed != 0;
    file->size            = existing->size;
    file->oldSize         = existing->size;
    file->oldFirstCluster = existing->start;
    file->oldLastCluster  = end.cluster;
    return true;
}

// The rest of the last cluster of the old part. What's there isn't in the file yet.
static bool writeOldCluster(FATXNewFile* file) {
    const FATXPartition* partition = file->partition;
    const uint32_t       start     = file->oldSize % partition->clusterSize & ~511;

    if (writePartition(partition, clusterOffset(partition, file->oldLastCluster) + start, &file->cluster[start], partition->clusterSize - start) == false) {
        return false;
    }
    file->isInOldCluster = false;
    file->clusterUsed    = 0;
    return true;
}

// The drive writes it from time to time. All at the end can take long, and whoever sent the file waits for that.
#define MAX_UNFLUSHED_SIZE (16 * 1024 * 1024)

static bool writeNextCluster(FATXNewFile* file) {
    FATXPartition* partition = file->partition;
    const uint32_t previous  = file->lastCluster != 0 ? file->lastCluster : file->oldLastCluster;
    uint32_t       clusterId;

    memset(&file->cluster[file->clusterUsed], 0, partition->clusterSize - file->clusterUsed);
    if (file->isInOldCluster) {
        return writeOldCluster(file);
    }

    clusterId = findFreeCluster(partition, previous);
    if (clusterId == 0 && previous != 0) {
        clusterId = findFreeCluster(partition, 0); // There may be some before it by now
    }
    if (clusterId == 0 || writePartition(partition, clusterOffset(partition, clusterId), file->cluster, partition->clusterSize) == false ||
        setChainMapEntry(partition, clusterId, FATX_CHAINMAP_END) == false) {
        return false;
    }
    if (file->lastCluster == 0) {
        file->firstCluster = clusterId;
    } else if (setChainMapEntry(partition, file->lastCluster, clusterId) == false) {
        setChainMapEntry(partition, clusterId, FATX_CHAINMAP_FREE);
        return false;
    }
    file->lastCluster = clusterId;
    file->clusterUsed = 0;
    file->unflushedSize += partition->clusterSize;
    if (file->unflushedSize >= MAX_UNFLUSHED_SIZE) {
        file->unflushedSize = 0;
        return flushPartition(partition);
    }
    return true;
}

bool FATXAppend(FATXNewFile* file, const uint8_t* data, uint32_t length) {
    if (length > 0xffffffff - file->size) {
        return false; // 4GB
    }
    while (length > 0) {
        const uint32_t space = file->partition->clusterSize - file->clusterUsed;
        const uint32_t part  = length < space ? length : space;

        memcpy(&file->cluster[file->clusterUsed], data, part);
        file->clusterUsed += part;
        file->size += part;
        data += part;
        length -= part;
        if (file->clusterUsed == file->partition->clusterSize && writeNextCluster(file) == false) {
            return false;
        }
    }
    return true;
}

// Adds what's new to the file, once it's on the disk
static bool extendOldFile(FATXNewFile* file, FolderSearch* search) {
    FATXPartition* partition = file->partition;
    int            unused    = -1; // Clusters after the end, from another time that was stopped here

    if (file->firstCluster != 0) {
        // Until the size is changed too, the file only has too many clusters. That's harmless. If this fails, nobody
        // knows what's on the disk, so they stay.
        if (readChainMapEntry(partition, file->oldLastCluster, &unused) == false ||
            setChainMapEntry(partition, file->oldLastCluster, file->firstCluster) == false || flushPartition(partition) == false) {
            return false;
        }
    }
    search->entry.FileSize = file->size;
    if (writeFolderEntry(partition, search->entryOffset, &search->entry) == false) {
        return false;
    }
    if (unused != -1) {
        freeClusterChain(partition, unused);
        flushPartition(partition);
    }
    return true;
}

static bool isOldFile(const FATXNewFile* file, const FolderSearch* search) {
    return search->found && search->entry.FirstCluster == file->oldFirstCluster && search->entry.FileSize == file->oldSize;
}

// Also cancels it if it fails
bool FATXFinishFile(FATXNewFile* file) {
    FolderSearch search;
    bool         result;

    if ((file->clusterUsed != 0 && writeNextCluster(file) == false) || flushPartition(file->partition) == false ||
        searchFolderToWrite(file->partition, file->folderCluster, file->name, &search) == false ||
        (search.found && (search.entry.Attrib & FATX_FILEATTR_DIRECTORY)) || (file->oldSize != 0 && isOldFile(file, &search) == false)) {
        FATXCancelFile(file);
        return false;
    }
    if (file->oldSize != 0) {
        result = extendOldFile(file, &search);
    } else {
        result = setFileEntry(file->partition, &search, file->name, file->firstCluster, file->size);
    }
    free(file->cluster);
    memset(file, 0, sizeof(*file));
    return result;
}

void FATXCancelFile(FATXNewFile* file) {
    if (file->firstCluster != 0) {
        freeClusterChain(file->partition, file->firstCluster);
        flushPartition(file->partition);
    }
    free(file->cluster);
    memset(file, 0, sizeof(*file));
}

// "BRFR" in this sector tells that the drive was formatted for the Xbox
#define BRFR_SECTOR 3

bool FATXSetBRFR(const uint8_t driveId) {
    uint8_t buffer[512];

    memset(buffer, 0, sizeof(buffer));
    for (uint32_t sector = 1; sector < 1024; sector++) { // The rest of the first 512KB
        if (BootIdeWriteSector(driveId, buffer, sector, DEFAULT_WRITE_RETRY)) {
            printk("\nFATXSetBRFR: Write error, sector %u   ", sector);
            printWarningMark();
            return false;
        }
    }

    // The number of boots comes after it, 0 here
    memcpy(buffer, "BRFR", 4);
    if (BootIdeWriteSector(driveId, buffer, BRFR_SECTOR, DEFAULT_WRITE_RETRY)) {
        printk("\nFATXSetBRFR: Write error, sector %u   ", BRFR_SECTOR);
        printWarningMark();
        return false;
    }

    driveInfo[driveId].isFATX = true;
    return true;
}

bool FATXCheckBRFR(const uint8_t driveId) {
    uint8_t buffer[512];

    if (BootIdeReadSector(driveId, buffer, BRFR_SECTOR, 0, sizeof(buffer))) {
        printk("\n\n\nFATXCheckBRFR : Unable to read sector %u\n", BRFR_SECTOR);
        return false;
    }

    if (memcmp(buffer, "BRFR", 4) == 0) {
        driveInfo[driveId].isFATX = true;
    }
    return true;
}

// Partition table. There are two copies of it:
// - Sector 0, for most BIOSes.
// - The end of the drive, the only one BIOSes with the Titan patch use. It's the last sector or, on drives with 4KB
//   physical sectors, the first sector of the last 4KB block. XBpartitioner and FATXplorer keep their backup there.

#define FREE_ENTRY {"                ", 0, 0, 0, 0, 0}

static const XboxPartitionTable defaultTable = {
    .Magic        = LBA48_Partition_Table_Magic,
    .Version      = TABLE_VERSION_32BIT,
    .TableEntries = {
                     {"XBOX DATA E     ", PE_PARTFLAGS_IN_USE, SECTOR_STORE, SECTORS_STORE, 0, 0},
                     {"XBOX SHELL C    ", PE_PARTFLAGS_IN_USE, SECTOR_SYSTEM, SECTORS_SYSTEM, 0, 0},
                     {"XBOX CACHE X    ", PE_PARTFLAGS_IN_USE, SECTOR_CACHE1, SECTORS_CACHE1, 0, 0},
                     {"XBOX CACHE Y    ", PE_PARTFLAGS_IN_USE, SECTOR_CACHE2, SECTORS_CACHE2, 0, 0},
                     {"XBOX CACHE Z    ", PE_PARTFLAGS_IN_USE, SECTOR_CACHE3, SECTORS_CACHE3, 0, 0},
                     {"XBOX EXTRA F    ", 0, SECTOR_EXTEND, 0, 0, 0},
                     {"XBOX EXTRA G    ", 0, SECTOR_EXTEND, 0, 0, 0},
                     FREE_ENTRY,
                     FREE_ENTRY,
                     FREE_ENTRY,
                     FREE_ENTRY,
                     FREE_ENTRY,
                     FREE_ENTRY,
                     FREE_ENTRY,
                     },
};

static bool isDriveWith4KSectors(const uint8_t driveId) {
    return driveInfo[driveId].physicalSectorSize >= 4096;
}

// Returns 0 if the drive only has room for the standard partitions
static uint64_t endTableSector(const uint8_t driveId) {
    const uint64_t totalSectors = driveInfo[driveId].sectorCount;

    if (totalSectors < SECTOR_EXTEND + SECTORS_PER_4KB) {
        return 0;
    }
    return isDriveWith4KSectors(driveId) ? (totalSectors & ~(uint64_t)(SECTORS_PER_4KB - 1)) - SECTORS_PER_4KB : totalSectors - 1;
}

uint64_t FATXGetUsableEnd(const uint8_t driveId) {
    const uint64_t tableSector = endTableSector(driveId);

    return (tableSector != 0 ? tableSector : driveInfo[driveId].sectorCount) & ~(uint64_t)(SECTORS_PER_4KB - 1);
}

static bool hasTableMagic(const XboxPartitionTable* table) {
    return memcmp(table->Magic, LBA48_Partition_Table_Magic, LBA48_Partition_Table_Magic_Size) == 0;
}

uint64_t FATXGetEntryStart(const XboxPartitionTableEntry* entry) {
    return ((uint64_t)entry->LBAStart_high << 32) | entry->LBAStart;
}

uint64_t FATXGetEntrySize(const XboxPartitionTableEntry* entry) {
    return ((uint64_t)entry->LBASize_high << 32) | entry->LBASize;
}

static bool isEntryInUse(const XboxPartitionTableEntry* entry) {
    return (entry->Flags & PE_PARTFLAGS_IN_USE) != 0;
}

static bool isSectorInPartition(const XboxPartitionTable* table, const uint64_t sector) {
    for (int i = 0; i < XboxPartitionTableEntryCount; i++) {
        const XboxPartitionTableEntry* entry = &table->TableEntries[i];

        if (isEntryInUse(entry) && sector >= FATXGetEntryStart(entry) && sector - FATXGetEntryStart(entry) < FATXGetEntrySize(entry)) {
            return true;
        }
    }
    return false;
}

// The end of the drive could hold anything: every partition has to make sense
static bool isTableUsable(const uint8_t driveId, const XboxPartitionTable* table) {
    int count = 0;

    if (hasTableMagic(table) == false) {
        return false;
    }
    for (int i = 0; i < XboxPartitionTableEntryCount; i++) {
        const XboxPartitionTableEntry* entry = &table->TableEntries[i];
        const uint64_t                 start = FATXGetEntryStart(entry), end = start + FATXGetEntrySize(entry);

        if (isEntryInUse(entry) == false) {
            continue;
        }
        if (end <= start || start < SECTOR_CACHE1 || end > driveInfo[driveId].sectorCount) {
            return false;
        }
        for (int j = i + 1; j < XboxPartitionTableEntryCount; j++) {
            const XboxPartitionTableEntry* other = &table->TableEntries[j];

            if (isEntryInUse(other) && start < FATXGetEntryStart(other) + FATXGetEntrySize(other) && FATXGetEntryStart(other) < end) {
                return false;
            }
        }
        count++;
    }
    return count > 0;
}

// Returns false if the drive doesn't have a table, or if it can't be read.
bool FATXReadPartitionTable(const uint8_t driveId, XboxPartitionTable* table) {
    const uint64_t endSector = endTableSector(driveId);

    if (BootIdeReadSector(driveId, table, 0, 0, sizeof(*table))) {
        printk("\n\n\nFATXReadPartitionTable : Unable to read MBR sector\n");
        return false;
    }
    if (hasTableMagic(table)) {
        return true;
    }
    return endSector != 0 && BootIdeReadSector(driveId, table, endSector, 0, sizeof(*table)) == 0 && isTableUsable(driveId, table);
}

bool FATXIsExtendedPartition(const uint8_t driveId, const XboxPartitionTable* table, const uint8_t partition) {
    const XboxPartitionTableEntry* entry = &table->TableEntries[partition];

    return partition >= FATX_FIRST_EXTENDED_PARTITION && partition < XboxPartitionTableEntryCount && isEntryInUse(entry) && FATXGetEntrySize(entry) != 0 &&
           FATXGetEntryStart(entry) >= SECTOR_EXTEND && FATXGetEntryStart(entry) + FATXGetEntrySize(entry) <= driveInfo[driveId].sectorCount;
}

char FATXGetExtendedLetter(const uint8_t partition) {
    return 'F' + partition - FATX_FIRST_EXTENDED_PARTITION;
}

bool FATXCheckMBR(const uint8_t driveId) {
    XboxPartitionTable table;

    return FATXReadPartitionTable(driveId, &table);
}

static bool writeTable(const uint8_t driveId, const uint64_t sector, const XboxPartitionTable* table) {
    if (BootIdeWriteSector(driveId, table, sector, DEFAULT_WRITE_RETRY)) {
        printk("\nFATXSetMBR: Write error, sector %u   ", (uint32_t)sector);
        printWarningMark();
        return false;
    }
    return true;
}

// Writes both copies. The one at the end of the drive is left out if a partition goes that far, it would damage a file.
bool FATXSetMBR(const uint8_t driveId, const XboxPartitionTable* p_table) {
    const uint64_t     endSector = endTableSector(driveId);
    XboxPartitionTable table     = *p_table;

    // First, so sector 0 still has the previous table if it fails
    if (endSector != 0 && isSectorInPartition(&table, endSector) == false) {
        table.Version = TABLE_VERSION_TITAN;
        if (writeTable(driveId, endSector, &table) == false) {
            return false;
        }
    }

    table.Version = p_table->Version == TABLE_VERSION_TITAN ? TABLE_VERSION_32BIT : p_table->Version;
    for (int i = 0; i < XboxPartitionTableEntryCount; i++) {
        const XboxPartitionTableEntry* entry = &table.TableEntries[i];

        if (isEntryInUse(entry) && (entry->LBAStart_high != 0 || entry->LBASize_high != 0)) {
            table.Version = TABLE_VERSION_48BIT;
        }
    }
    if (writeTable(driveId, 0, &table) == false) {
        return false;
    }

    driveInfo[driveId].hasPartitionTable = true;
    return true;
}

void FATXSetInitMBR(const uint8_t driveId) {
    FATXSetMBR(driveId, &defaultTable);
}

// Drives without a partition table

typedef enum {
    ROOT_UNREADABLE,
    ROOT_UNKNOWN, // Not a folder, or not an obvious one
    ROOT_EMPTY,
    ROOT_WITH_FILES,
} RootContent;

static bool readSignature(const uint8_t driveId, const uint64_t sector, bool* isFATX) {
    uint32_t   buffer[512 / 4] = {0};
    const bool isRead          = BootIdeReadSector(driveId, buffer, sector, 0, sizeof(buffer)) == 0;

    *isFATX                    = isRead && buffer[0] == FATX_PARTITION_MAGIC;
    return isRead;
}

static bool isValidEntry(const FATXPartition* partition, const FATXDIRINFO* entry) {
    if (entry->FilenameLength > FATX_FILENAME_MAX || entry->FirstCluster > partition->clusterCount) {
        return false;
    }
    for (int i = 0; i < entry->FilenameLength; i++) {
        if (entry->Filename[i] < ' ' || entry->Filename[i] > '~') {
            return false;
        }
    }
    return true;
}

// The place of the root folder depends on the size of the partition. With the wrong size, there's something else.
static RootContent getRootContent(const uint8_t driveId, const uint64_t start, const uint64_t end) {
    FATXPartition* partition = OpenFATXPartition(driveId, start, (end - start) * 512);
    FATXDIRINFO    entries[512 / FATX_DIRECTORYENTRY_SIZE], emptyEntry;
    RootContent    content = ROOT_EMPTY;

    if (partition == NULL) {
        return ROOT_UNKNOWN;
    }
    memset(&emptyEntry, 0xff, sizeof(emptyEntry));

    if (readPartition(partition, partition->cluster1Address, entries, sizeof(entries)) == false) {
        content = ROOT_UNREADABLE;
    } else {
        for (int i = 0; i < sizeof(entries) / sizeof(entries[0]); i++) {
            if (isEndOfFolder(&entries[i])) {
                if (content == ROOT_EMPTY && memcmp(&entries[i], &emptyEntry, sizeof(emptyEntry)) != 0) {
                    content = ROOT_UNKNOWN; // Zeros are everywhere on a drive
                }
                break;
            }
            if (entries[i].FilenameLength == FATX_DELETED_ENTRY) {
                continue;
            }
            if (isValidEntry(partition, &entries[i]) == false) {
                content = ROOT_UNKNOWN;
                break;
            }
            content = ROOT_WITH_FILES;
        }
    }
    CloseFATXPartition(partition);
    return content;
}

// The end of the last partition. That's where the copy of the table starts, unless a file is in the way.
static uint64_t findLastEnd(const uint8_t driveId, const uint64_t start) {
    const uint64_t totalSectors = driveInfo[driveId].sectorCount;
    const uint64_t usableEnd    = FATXGetUsableEnd(driveId);
    FATXPartition *whole, *usable;
    bool           isUsable = false;

    if (usableEnd <= start) {
        return totalSectors;
    }

    whole  = OpenFATXPartition(driveId, start, (totalSectors - start) * 512);
    usable = OpenFATXPartition(driveId, start, (usableEnd - start) * 512);
    if (whole != NULL && usable != NULL) {
        const uint32_t lastCluster = lastUsableCluster(whole);
        uint32_t       entry;

        if (whole->cluster1Address != usable->cluster1Address) {
            isUsable = getRootContent(driveId, start, usableEnd) >= ROOT_EMPTY;
        } else {
            isUsable = lastCluster == lastUsableCluster(usable) || (readRawChainMapEntry(whole, lastCluster, &entry) && entry == FATX_CHAINMAP_FREE);
        }
    }
    CloseFATXPartition(whole);
    CloseFATXPartition(usable);
    return isUsable ? usableEnd : totalSectors;
}

static void setEntry(XboxPartitionTableEntry* entry, const uint64_t start, const uint64_t size) {
    entry->Flags         = PE_PARTFLAGS_IN_USE;
    entry->LBAStart      = (uint32_t)start;
    entry->LBAStart_high = start >> 32;
    entry->LBASize       = (uint32_t)size;
    entry->LBASize_high  = size >> 32;
}

// Higher is better
static int rateLayout(const RootContent rootOfF, const bool hasG) {
    if (hasG && rootOfF >= ROOT_EMPTY) {
        return rootOfF == ROOT_WITH_FILES ? 5 : 4;
    }
    if (rootOfF >= ROOT_EMPTY) {
        return rootOfF == ROOT_WITH_FILES ? 3 : 2;
    }
    return hasG ? 1 : 0; // G: alone could be what's left of an old one
}

// Make a table with the F: and G: that are on the drive. Returns false if something can't be read, then one could be missing.
static bool findPartitions(const uint8_t driveId, XboxPartitionTable* table) {
    const uint64_t totalSectors = driveInfo[driveId].sectorCount;
    const uint64_t half         = totalSectors > SECTOR_EXTEND ? (totalSectors - SECTOR_EXTEND) / 2 : 0;
    const uint64_t usableHalf   = totalSectors > SECTOR_EXTEND ? (FATXGetUsableEnd(driveId) - SECTOR_EXTEND) / 2 : 0;
    // F: starts after E:, and G: after F:. These are the sizes of F: in the layouts of this version and older ones, some
    // of them left a sector in between.
    const uint64_t sizes[]      = {
        LBASIZE_137GB,
        LBASIZE_137GB + 1,
        usableHalf & ~(uint64_t)(SECTORS_PER_4KB - 1),
        half,
        half + 1,
        half + 2,
        LBASIZE_1024GB,
        LBASIZE_1024GB + 1,
    };
    uint64_t endF, startG = 0;
    int      best = 0;
    bool     hasF, isRead;

    memcpy(table, &defaultTable, sizeof(*table));
    if (totalSectors <= SECTOR_EXTEND) {
        return true;
    }

    isRead = readSignature(driveId, SECTOR_EXTEND, &hasF);
    for (int i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        const uint64_t start = SECTOR_EXTEND + sizes[i];
        RootContent    root;
        bool           hasG;

        if (sizes[i] == 0 || start >= totalSectors) {
            continue;
        }
        isRead = readSignature(driveId, start, &hasG) && isRead;
        root   = hasF ? getRootContent(driveId, SECTOR_EXTEND, start) : ROOT_UNKNOWN;
        isRead = root != ROOT_UNREADABLE && isRead;
        if (rateLayout(root, hasG) > best) {
            best   = rateLayout(root, hasG);
            startG = start;
        }
    }

    // F: can also go up to the end of the drive
    endF = findLastEnd(driveId, SECTOR_EXTEND);
    if (hasF) {
        const RootContent root = getRootContent(driveId, SECTOR_EXTEND, endF);

        isRead                 = root != ROOT_UNREADABLE && isRead;
        if (rateLayout(root, false) > best) {
            startG = 0;
        }
    }
    if (startG != 0) {
        endF = startG;
    }

    if (hasF) {
        setEntry(&table->TableEntries[FATX_FIRST_EXTENDED_PARTITION], SECTOR_EXTEND, endF - SECTOR_EXTEND);
    }
    if (startG != 0) {
        bool hasG;

        isRead = readSignature(driveId, startG, &hasG) && isRead;
        if (hasG) {
            setEntry(&table->TableEntries[FATX_FIRST_EXTENDED_PARTITION + 1], startG, findLastEnd(driveId, startG) - startG);
        }
    }
    return isRead;
}

bool FATXIsTableMissing(const uint8_t driveId) {
    XboxPartitionTable table;

    return driveInfo[driveId].isFATX && BootIdeReadSector(driveId, &table, 0, 0, sizeof(table)) == 0 &&
           hasTableMagic(&table) == false;
}

bool FATXFindTable(const uint8_t driveId, XboxPartitionTable* table) {
    return FATXReadPartitionTable(driveId, table) || findPartitions(driveId, table);
}

// Drives by their letter

// F or G
static FATXPartition* openExtendedDrive(const uint8_t driveId, const char letter) {
    const uint64_t                 totalSectors = driveInfo[driveId].sectorCount;
    XboxPartitionTable             table;
    const XboxPartitionTableEntry* entry = &table.TableEntries[FATX_FIRST_EXTENDED_PARTITION + letter - 'F'];

    if (totalSectors <= SECTOR_EXTEND || BootIdeReadSector(driveId, &table, 0, 0, sizeof(table))) {
        return NULL;
    }
    FATXFindTable(driveId, &table);

    if (isEntryInUse(entry) == false || FATXGetEntryStart(entry) < SECTOR_EXTEND || FATXGetEntryStart(entry) >= totalSectors || FATXGetEntrySize(entry) == 0) {
        return NULL;
    }
    return OpenFATXPartition(driveId, FATXGetEntryStart(entry), FATXGetEntrySize(entry) * 512);
}

FATXPartition* FATXOpenDrive(const uint8_t driveId, const char letter) {
    switch (letter) {
    case 'C':
        return OpenFATXPartition(driveId, SECTOR_SYSTEM, SYSTEM_SIZE);
    case 'E':
        return OpenFATXPartition(driveId, SECTOR_STORE, (uint64_t)SECTORS_STORE * 512);
    case 'X':
        return OpenFATXPartition(driveId, SECTOR_CACHE1, (uint64_t)SECTORS_CACHE1 * 512);
    case 'Y':
        return OpenFATXPartition(driveId, SECTOR_CACHE2, (uint64_t)SECTORS_CACHE2 * 512);
    case 'Z':
        return OpenFATXPartition(driveId, SECTOR_CACHE3, (uint64_t)SECTORS_CACHE3 * 512);
    case 'F':
    case 'G':
        return openExtendedDrive(driveId, letter);
    default:
        return NULL;
    }
}

// Formatting

// Most a drive takes in a single command
#define MAX_WRITE_SECTORS 256

// Everything here is in 512-byte sectors, unless noted otherwise.
typedef struct {
    uint8_t     driveId;
    char        volumeID;
    const char* label; // Shown at the start of each line, if not NULL
    bool        verbose;
    uint64_t    start;
    uint64_t    size;
    uint32_t    clusterSize;
    uint8_t     usedClusters; // From the start: the root folder, then the ones in it
    uint32_t    clearSize;    // Cleared from the first cluster on
    uint8_t     clearValue;   // 0x00 or 0xff, both are the end of a folder
} FormatParams;

static bool failedWrite(const uint64_t sector) {
    printk("\nWrite error, sector %u   ", (uint32_t)sector);
    printWarningMark();
    return false;
}

static bool writeSectors(const uint8_t driveId, const uint64_t sector, const void* data, const uint32_t count) {
    return BootIdeWriteMultiple(driveId, data, sector, count, DEFAULT_WRITE_RETRY) == 0 || failedWrite(sector);
}

static bool fillSectors(const uint8_t driveId, uint64_t sector, uint32_t count, const uint8_t value) {
    uint8_t* buffer = malloc(MAX_WRITE_SECTORS * 512);
    bool     result = true;

    if (buffer == NULL) {
        printk("\nOut of memory   ");
        printWarningMark();
        return false;
    }
    memset(buffer, value, MAX_WRITE_SECTORS * 512);

    while (count > 0 && result) {
        const uint32_t length = count < MAX_WRITE_SECTORS ? count : MAX_WRITE_SECTORS;

        result                = writeSectors(driveId, sector, buffer, length);
        sector += length;
        count -= length;
    }
    free(buffer);
    return result;
}

static void startStep(const FormatParams* params, const char* step) {
    if (params->verbose == false) {
        return;
    }
    if (params->label != NULL) {
        printk("%s  %s   ", params->label, step);
    } else {
        printk("\n\n%s   ", step);
    }
}

static void endStep(const FormatParams* params) {
    if (params->verbose) {
        printSuccessMark();
    }
}

static bool writePartitionHeader(const FormatParams* params) {
    PARTITIONHEADER header;

    memset(&header, 0xff, sizeof(header));
    header.magic       = FATX_PARTITION_MAGIC;
    header.volumeID    = params->volumeID; // Goes with the HDD.
    header.clusterSize = params->clusterSize;
    header.nbFAT       = 1; // Always 1.
    header.unknown     = 0; // Always 0.
    return writeSectors(params->driveId, params->start, &header, sizeof(header) / 512);
}

static uint32_t chainMapSectors(const FormatParams* params) {
    return chainMapTableSize(params->size / params->clusterSize) / 512;
}

static bool writeEmptyChainMap(const FormatParams* params) {
    const uint64_t start = params->start + FATX_PARTITION_HEADERSIZE / 512;
    uint8_t        sector[512];

    if (fillSectors(params->driveId, start, chainMapSectors(params), 0x00) == false) {
        return false;
    }
    // Entry 0 isn't a cluster, it holds 0xFFF8 or 0xFFFFFFF8. The clusters in use are a single cluster long.
    memset(sector, 0x00, sizeof(sector));
    memset(sector, 0xff, (1 + params->usedClusters) * chainMapEntrySize(params->size / params->clusterSize));
    sector[0] = 0xf8;
    return writeSectors(params->driveId, start, sector, 1);
}

static uint64_t firstClusterSector(const FormatParams* params) {
    return params->start + FATX_PARTITION_HEADERSIZE / 512 + chainMapSectors(params);
}

// Everything but the content of the root folder. The last step is left open, end it with endStep().
static bool formatPartition(const FormatParams* params, const char* lastStep) {
    startStep(params, "Writing Boot Block.");
    if (writePartitionHeader(params) == false) {
        return false;
    }
    endStep(params);

    startStep(params, "Writing Cluster Chain map.");
    if (writeEmptyChainMap(params) == false) {
        return false;
    }
    endStep(params);

    startStep(params, lastStep);
    return fillSectors(params->driveId, firstClusterSector(params), params->clearSize, params->clearValue);
}

static bool prepareDrive(const uint8_t driveId) {
    return driveInfo[driveId].isFATX || FATXSetBRFR(driveId);
}

void FATXFormatCacheDrives(const uint8_t driveId, const bool verbose) {
    static const struct {
        uint32_t    start;
        const char* label;
    } drives[] = {
        {SECTOR_CACHE1, "X:"},
        {SECTOR_CACHE2, "Y:"},
        {SECTOR_CACHE3, "Z:"},
    };

    VIDEO_ATTR = COLOR_LIGHT_GRAY;

    if (prepareDrive(driveId) == false) {
        return;
    }

    for (int i = 0; i < sizeof(drives) / sizeof(drives[0]); i++) {
        const FormatParams params = {
            .driveId      = driveId,
            .volumeID     = drives[i].label[0],
            .label        = drives[i].label,
            .verbose      = verbose,
            .start        = drives[i].start,
            .size         = SECTORS_CACHE1,
            .clusterSize  = FATX16CLUSTERSIZE / 512,
            .usedClusters = 1,
            .clearSize    = 2 * FATX16CLUSTERSIZE / 512,
            .clearValue   = 0x00,
        };

        if (verbose) {
            printk("\n\n");
        }
        if (formatPartition(&params, "Finalizing.") == false) {
            return;
        }
        endStep(&params);
    }
}

void FATXFormatDriveC(const uint8_t driveId, const bool verbose) {
    const FormatParams params = {
        .driveId      = driveId,
        .volumeID     = 'C',
        .verbose      = verbose,
        .start        = SECTOR_SYSTEM,
        .size         = SECTORS_SYSTEM,
        .clusterSize  = FATX16CLUSTERSIZE / 512,
        .usedClusters = 1,
        .clearSize    = 2 * FATX16CLUSTERSIZE / 512,
        .clearValue   = 0x00,
    };

    if (prepareDrive(driveId) && formatPartition(&params, "Finalizing.")) {
        endStep(&params);
    }
}

// Clusters of the folders every E: drive has
enum {
    CLUSTER_TDATA = FATX_ROOT_FAT_CLUSTER + 1,
    CLUSTER_TDATA_FFFE0000,
    CLUSTER_UDATA,
    CLUSTER_UDATA_MUSIC,
    CLUSTER_CACHE,
};

static bool writeFolder(const FormatParams* params, const uint32_t cluster, const FATXDIRINFO* entries) {
    return writeSectors(params->driveId, firstClusterSector(params) + (cluster - FATX_ROOT_FAT_CLUSTER) * params->clusterSize, entries, 1);
}

static bool writeDefaultFolders(const FormatParams* params) {
    FATXDIRINFO entries[512 / FATX_DIRECTORYENTRY_SIZE];

    memset(entries, 0xff, sizeof(entries));
    initEntry(&entries[0], "TDATA", CLUSTER_TDATA);
    initEntry(&entries[1], "UDATA", CLUSTER_UDATA);
    initEntry(&entries[2], "CACHE", CLUSTER_CACHE);
    if (writeFolder(params, FATX_ROOT_FAT_CLUSTER, entries) == false) {
        return false;
    }

    memset(entries, 0x00, sizeof(entries));
    initEntry(&entries[0], "FFFE0000", CLUSTER_TDATA_FFFE0000);
    if (writeFolder(params, CLUSTER_TDATA, entries) == false) {
        return false;
    }

    memset(entries, 0x00, sizeof(entries));
    initEntry(&entries[0], "Music", CLUSTER_UDATA_MUSIC);
    return writeFolder(params, CLUSTER_UDATA, entries);
}

void FATXFormatDriveE(const uint8_t driveId, const bool verbose) {
    const FormatParams params = {
        .driveId      = driveId,
        .volumeID     = 'E',
        .verbose      = verbose,
        .start        = SECTOR_STORE,
        .size         = SECTORS_STORE,
        .clusterSize  = FATX16CLUSTERSIZE / 512,
        .usedClusters = CLUSTER_CACHE,
        .clearSize    = (CLUSTER_CACHE + 1) * FATX16CLUSTERSIZE / 512,
        .clearValue   = 0x00,
    };

    if (prepareDrive(driveId) && formatPartition(&params, "Finalizing, creating directories.") && writeDefaultFolders(&params)) {
        endStep(&params);
    }
}

// Add or change a partition in the table of the drive. The default table is used if there's none yet.
static bool setPartitionTableEntry(const uint8_t driveId, const uint8_t partition, const uint64_t lbaStart, const uint64_t lbaSize) {
    XboxPartitionTable       table;
    XboxPartitionTableEntry* entry = &table.TableEntries[partition];

    if (driveInfo[driveId].hasPartitionTable == false) {
        memcpy(&table, &defaultTable, sizeof(table));
    } else if (FATXReadPartitionTable(driveId, &table) == false) {
        VIDEO_ATTR = COLOR_RED;
        printk("\n\1                Unable to read Partition Table sector");
        printWarningMark();
        return false;
    }

    // This one replaces the ones that were in the same place
    for (int i = FATX_FIRST_EXTENDED_PARTITION; i < XboxPartitionTableEntryCount; i++) {
        const XboxPartitionTableEntry* other = &table.TableEntries[i];

        if (i != partition && lbaStart < FATXGetEntryStart(other) + FATXGetEntrySize(other) && FATXGetEntryStart(other) < lbaStart + lbaSize) {
            table.TableEntries[i] = defaultTable.TableEntries[i];
        }
    }

    printk("\n\n\nWriting partition table in MBR.   ");
    setEntry(entry, lbaStart, lbaSize);
    if (FATXSetMBR(driveId, &table) == false) {
        return false;
    }
    printSuccessMark();
    return true;
}

static void formatExtendedDrive(const uint8_t driveId, const uint8_t partition, const uint64_t lbaStart, const uint64_t lbaSize, const bool isInTable) {
    const uint32_t     clusterSize = CalculateClusterSize(lbaSize) * 2; // From KB to sectors
    const FormatParams params      = {
             .driveId      = driveId,
             .volumeID     = FATXGetExtendedLetter(partition),
             .verbose      = true,
             .start        = lbaStart,
             .size         = lbaSize,
             .clusterSize  = clusterSize,
             .usedClusters = 1,
             .clearSize    = 2 * clusterSize,
             .clearValue   = 0xff,
    };

    if (partition >= XboxPartitionTableEntryCount) {
        VIDEO_ATTR = COLOR_RED;
        printk("\n\1                Partition index out of bounds");
        printWarningMark();
        return;
    }

    if (firstClusterSector(&params) - lbaStart + params.clearSize > lbaSize) {
        VIDEO_ATTR = COLOR_RED;
        printk("\n\1                Partition is too small");
        printWarningMark();
        return;
    }

    VIDEO_ATTR = COLOR_LIGHT_GRAY;

    if (prepareDrive(driveId) && (isInTable || setPartitionTableEntry(driveId, partition, lbaStart, lbaSize)) && formatPartition(&params, "Finalizing.")) {
        endStep(&params);
    }
}

void FATXFormatExtendedDrive(const uint8_t driveId, const uint8_t partition, const uint64_t lbaStart, const uint64_t lbaSize) {
    formatExtendedDrive(driveId, partition, lbaStart, lbaSize, false);
}

void FATXFormatExistingDrive(const uint8_t driveId, const uint8_t partition) {
    XboxPartitionTable table;

    if (FATXReadPartitionTable(driveId, &table) == false || FATXIsExtendedPartition(driveId, &table, partition) == false) {
        VIDEO_ATTR = COLOR_RED;
        printk("\n\1                Partition not found");
        printWarningMark();
        return;
    }
    formatExtendedDrive(driveId, partition, FATXGetEntryStart(&table.TableEntries[partition]), FATXGetEntrySize(&table.TableEntries[partition]), true);
}
