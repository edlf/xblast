// SPDX-License-Identifier: GPL-2.0-only

// Functions for processing FATX partitions
// (c) 2001 Andrew de Quincey

#include "BootFATX.h"
#include "BootIde.h"
#include "BootVideo.h"
#include "lib/cromwell/cromString.h"
#include "sortHelpers.h"
#include "statusMessages.h"
#include "stdlib.h"
#include "string.h"

static int      FATXRawRead(const uint8_t driveId, uint64_t sector, uint64_t byte_offset, int byte_len, uint8_t* buf);
static bool     LoadFATXCluster(const FATXPartition* partition, const int clusterId, uint8_t* clusterData);
static int      _FATXFindFile(FATXPartition* partition, char* filename, int clusterId, FATXFILEINFO* fileinfo);
static uint32_t getNextClusterInChain(FATXPartition* partition, const int clusterId);

#undef FATX_DEBUG

#define FATX_NO_CHAINMAP_SECTOR 0xffffffff

// Chain map entries. The end marker is cut to 16 bits on small partitions.
#define FATX_CHAINMAP_FREE 0
#define FATX_CHAINMAP_END  0xffffffff

// FilenameLength of a deleted file
#define FATX_DELETED_ENTRY 0xE5

// #define FATX_INFO

static XboxPartitionTable BackupPartTbl =
    {
        {'*', '*', '*', '*', 'P', 'A', 'R', 'T', 'I', 'N', 'F', 'O', '*', '*', '*', '*'},
        TABLE_VERSION_32BIT,
        {0},
        {
         {{'X', 'B', 'O', 'X', ' ', 'D', 'A', 'T', 'A', ' ', 'E', ' ', ' ', ' ', ' ', ' '}, PE_PARTFLAGS_IN_USE, SECTOR_STORE, SECTORS_STORE, 0, 0},
         {{'X', 'B', 'O', 'X', ' ', 'S', 'H', 'E', 'L', 'L', ' ', 'C', ' ', ' ', ' ', ' '}, PE_PARTFLAGS_IN_USE, SECTOR_SYSTEM, SECTORS_SYSTEM, 0, 0},
         {{'X', 'B', 'O', 'X', ' ', 'C', 'A', 'C', 'H', 'E', ' ', 'X', ' ', ' ', ' ', ' '}, PE_PARTFLAGS_IN_USE, SECTOR_CACHE1, SECTORS_CACHE1, 0, 0},
         {{'X', 'B', 'O', 'X', ' ', 'C', 'A', 'C', 'H', 'E', ' ', 'Y', ' ', ' ', ' ', ' '}, PE_PARTFLAGS_IN_USE, SECTOR_CACHE2, SECTORS_CACHE2, 0, 0},
         {{'X', 'B', 'O', 'X', ' ', 'C', 'A', 'C', 'H', 'E', ' ', 'Z', ' ', ' ', ' ', ' '}, PE_PARTFLAGS_IN_USE, SECTOR_CACHE3, SECTORS_CACHE3, 0, 0},
         {{'X', 'B', 'O', 'X', ' ', 'E', 'X', 'T', 'R', 'A', ' ', 'F', ' ', ' ', ' ', ' '}, 0, SECTOR_EXTEND, 0, 0, 0},
         {{'X', 'B', 'O', 'X', ' ', 'E', 'X', 'T', 'R', 'A', ' ', 'G', ' ', ' ', ' ', ' '}, 0, SECTOR_EXTEND + 0, 0, 0, 0},
         {{' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' '}, 0, 0, 0, 0, 0},
         {{' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' '}, 0, 0, 0, 0, 0},
         {{' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' '}, 0, 0, 0, 0, 0},
         {{' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' '}, 0, 0, 0, 0, 0},
         {{' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' '}, 0, 0, 0, 0, 0},
         {{' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' '}, 0, 0, 0, 0, 0},
         {{' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' '}, 0, 0, 0, 0, 0},
         }
};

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

static bool readChainMapEntry(FATXPartition* partition, const uint32_t clusterId, int* next);

static bool checkForLastDirectoryEntry(const uint8_t* entry) {
    // if the filename length byte is 0 or 0xff, this is the last entry
    if ((entry[0] == 0xff) || (entry[0] == 0)) {
        return true;
    }

    // wasn't last entry
    return false;
}

// List the files and folders of a folder, in the order they are on disk. Returns how many, or -1 if it can't be read.
int FATXReadDir(FATXPartition* partition, uint32_t clusterId, DirEntry* entries, int maxEntries) {
    const int entriesPerCluster = partition->clusterSize / FATX_DIRECTORYENTRY_SIZE;
    uint8_t*  clusterData       = malloc(partition->clusterSize);
    int       count             = 0;
    int       nextClusterId     = clusterId;

    if (clusterData == NULL) {
        return -1;
    }

    // A folder can't have more than FATX_MAX_FILES_FOLDER entries. Also stops on a chain that loops.
    for (int seen = 0; nextClusterId != -1 && seen < FATX_MAX_FILES_FOLDER; seen += entriesPerCluster) {
        if (LoadFATXCluster(partition, nextClusterId, clusterData) == false) {
            free(clusterData);
            return -1;
        }

        for (int i = 0; i < entriesPerCluster; i++) {
            const FATXDIRINFO* info = (const FATXDIRINFO*)(clusterData + i * FATX_DIRECTORYENTRY_SIZE);

            if (checkForLastDirectoryEntry((const uint8_t*)info) || count >= maxEntries) {
                free(clusterData);
                return count;
            }

            // Skips deleted files too, their size is 0xE5.
            if (info->FilenameLength > FATX_FILENAME_MAX) {
                continue;
            }

            memcpy(entries[count].name, info->Filename, info->FilenameLength);
            entries[count].name[info->FilenameLength] = '\0';
            entries[count].isDirectory                = (info->Attrib & FATX_FILEATTR_DIRECTORY) != 0;
            entries[count].start                      = info->FirstCluster;
            entries[count].size                       = info->FileSize;
            count++;
        }

        if (readChainMapEntry(partition, nextClusterId, &nextClusterId) == false) {
            free(clusterData);
            return -1;
        }
    }

    free(clusterData);
    return count;
}

int FATXFindDir(FATXPartition* partition, int clusterId, char* dir) {
    uint8_t* curEntry;
    uint8_t  clusterData[partition->clusterSize];
    int      i = 0;
    uint32_t filenameSize;
    uint32_t flags;
    uint32_t entryClusterId;
    char     foundFilename[50];

    while (clusterId != -1) {
        // load cluster data
        LoadFATXCluster(partition, clusterId, clusterData);

        // loop through it, outputing entries
        for (i = 0; i < partition->clusterSize / FATX_DIRECTORYENTRY_SIZE; i++) {
            // work out the currentEntry
            curEntry = clusterData + (i * FATX_DIRECTORYENTRY_SIZE);

            // first of all, check that it isn't an end of directory marker
            if (checkForLastDirectoryEntry(curEntry)) {
                return -1;
            }

            // get the filename size
            filenameSize = curEntry[0];

            // check if file is deleted
            if (filenameSize == 0xE5) {
                continue;
            }

            // check size is OK
            if ((filenameSize < 1) || (filenameSize > FATX_FILENAME_MAX)) {
#ifdef FATX_INFO
                printk("Invalid filename size: %i\n", filenameSize);
#endif
                continue;
            }

            // extract the filename
            memset(foundFilename, 0, 50);
            memcpy(foundFilename, curEntry + 2, filenameSize);
            foundFilename[filenameSize] = 0;

            // get rest of data
            flags                       = curEntry[1];
            entryClusterId              = *((uint32_t*)(curEntry + 0x2c));

            // is it what we're looking for...  We use _strncasecmp since fatx
            // isnt case sensitive.
            if (strlen(dir) == strlen(foundFilename) && _strncasecmp(foundFilename, dir, strlen(dir)) == 0) {
                if (flags & FATX_FILEATTR_DIRECTORY) {
                    return entryClusterId;
                } else {
                    return -1;
                }
            }
        }
        // Find next cluster
        clusterId = getNextClusterInChain(partition, clusterId);
    }
    return 0; // Keep compiler happy.
}

bool LoadFATXFile(FATXPartition* partition, char* filename, FATXFILEINFO* fileinfo) {
    if (partition == NULL) {
        VIDEO_ATTR = COLOR_LIGHT_GRAY;
#ifdef FATX_INFO
        printk("LoadFATXFile : no open FATX partition\n");
#endif
    } else {
        if (FATXFindFile(partition, filename, FATX_ROOT_FAT_CLUSTER, fileinfo)) {
#ifdef FATX_DEBUG
            printk("ClusterID : %d\n", fileinfo->clusterId);
            printk("fileSize  : %d\n", fileinfo->fileSize);
#endif
            fileinfo->buffer = malloc(fileinfo->fileSize);
            if (fileinfo->buffer == NULL) {
                return false;
            }
            memset(fileinfo->buffer, 0, fileinfo->fileSize);
            if (FATXLoadFromDisk(partition, fileinfo)) {
                return true;
            } else {
#ifdef FATX_INFO
                printk("LoadFATXFile : error loading %s\n", filename);
#endif
                free(fileinfo->buffer);
                return false;
            }
        } else {
#ifdef FATX_INFO
            printk("LoadFATXFile : file %s not found\n", filename);
#endif
            return false;
        }
    }
    return false;
}

static bool hasFATXSignature(const uint8_t driveId, const uint64_t block) {
    uint8_t ba[512];

    if (BootIdeReadSector(driveId, &ba[0], block, 0, 512)) {
        VIDEO_ATTR = COLOR_LIGHT_GRAY;
#ifdef FATX_INFO
        printk("hasFATXSignature : Unable to read FATX sector\n");
#endif
        return false;
    } else {
        if ((ba[0] == 'F') && (ba[1] == 'A') && (ba[2] == 'T') && (ba[3] == 'X')) {
            return true;
        } else {
            return false;
        }
    }
}

// The cluster size in the header is in sectors of the drive, everything else here uses 512-byte sectors.
static FATXPartition* openPartition(const uint8_t driveId, uint64_t partitionOffset, uint64_t partitionSize, uint32_t sectorSize) {
    uint8_t        partitionInfo[FATX_PARTITION_HEADERSIZE];
    FATXPartition* partition;
    int            readSize;
    uint32_t       chainTableSize;
    uint32_t       sectorsPerCluster;
    uint32_t       clusterSize;
    uint32_t       clusterShift = 0;
    bool           isGuess      = false;

#ifdef FATX_DEBUG
    printk("OpenFATXPartition : Read partition header\n");
#endif
    // load the partition header
    readSize = FATXRawRead(driveId, partitionOffset, 0, FATX_PARTITION_HEADERSIZE, (uint8_t*)&partitionInfo);

    if (readSize != FATX_PARTITION_HEADERSIZE) {
        VIDEO_ATTR = COLOR_LIGHT_GRAY;
#ifdef FATX_INFO
        printk("OpenFATXPartition : Out of data while reading partition header\n");
#endif
        return NULL;
    }

    // check the magic
    if (*((uint32_t*)&partitionInfo) != FATX_PARTITION_MAGIC) {
        VIDEO_ATTR = COLOR_LIGHT_GRAY;
#ifdef FATX_INFO
        printk("OpenFATXPartition : No FATX partition found at requested offset\n");
#endif
        return NULL;
    }

    // Cluster size is a power of 2. It goes from 16KB up to 512KB on huge partitions.
    sectorsPerCluster = ((PARTITIONHEADER*)partitionInfo)->clusterSize;
    if (sectorsPerCluster == 0 || sectorsPerCluster > 1024 || (sectorsPerCluster & (sectorsPerCluster - 1))) {
#ifdef FATX_INFO
        printk("OpenFATXPartition : Invalid cluster size\n");
#endif
        return NULL;
    }
    // The Xbox kernel doesn't accept clusters smaller than 4KB. This is the content of a drive with 4KB sectors, a
    // memory unit for example, on a drive that has smaller ones.
    if (driveId >= FATX_FIRST_USB_DRIVE && sectorsPerCluster * sectorSize < 4096) {
        sectorSize = 4096;
        isGuess    = true;
    }
    clusterSize = sectorsPerCluster * sectorSize;
    if (clusterSize > 1024 * 512) {
        return NULL;
    }
    while (clusterSize > 1) {
        clusterSize >>= 1;
        clusterShift++;
    }
    if ((partitionSize >> clusterShift) == 0 || (partitionSize >> clusterShift) > 0x0ffffff0) {
        return NULL;
    }

#ifdef FATX_DEBUG
    printk("OpenFATXPartition : Allocating Partition struct\n");
#endif
    // make up new structure
    partition = (FATXPartition*)malloc(sizeof(FATXPartition));
    if (partition == NULL) {
#ifdef FATX_INFO
        printk("OpenFATXPartition : Out of memory\n");
#endif
        return NULL;
    }
#ifdef FATX_DEBUG
    printk("OpenFATXPartition : Allocating Partition struct done\n");
#endif
    memset(partition, 0, sizeof(FATXPartition));

    // setup the easy bits
    partition->nDriveIndex       = driveId;
    partition->partitionStart    = partitionOffset;
    partition->partitionSize     = partitionSize;
    partition->clusterSize       = 1 << clusterShift;
    partition->clusterCount      = partitionSize >> clusterShift;
    partition->chainMapEntrySize = chainMapEntrySize(partition->clusterCount);
    partition->chainMapSector    = FATX_NO_CHAINMAP_SECTOR;

    chainTableSize               = chainMapTableSize(partition->clusterCount);

#ifdef FATX_DEBUG
    printk("Part stats : CL Count    %d \n", partition->clusterCount);
    printk("Part stats : CL Size    %d \n", partition->clusterSize);
    printk("Part stats : CM Size    %d \n", partition->chainMapEntrySize);
    printk("Part stats : Table Size    %d \n", chainTableSize);
    printk("Part stats : Part Size    %d \n", partition->partitionSize);
#endif

    partition->isReadOnly      = isGuess;
    partition->cluster1Address = ((FATX_PARTITION_HEADERSIZE + chainTableSize));

    return partition;
}

FATXPartition* OpenFATXPartition(const uint8_t driveId, uint64_t partitionOffset, uint64_t partitionSize) {
    return openPartition(driveId, partitionOffset, partitionSize, 512);
}

// Memory units don't have a partition table, FATX starts with the first sector.
FATXPartition* FATXOpenUSBDrive(const uint32_t usbDrive, const USB_STORAGE_INFO* info) {
    return openPartition(FATX_FIRST_USB_DRIVE + usbDrive, 0, info->sectorCount * info->sectorSize, info->sectorSize);
}

// Does the root folder start with something that looks like a file or a folder?
static bool hasFileInRoot(FATXPartition* partition) {
    uint8_t            sector[512];
    const FATXDIRINFO* entry = (const FATXDIRINFO*)sector;

    if (FATXRawRead(partition->nDriveIndex, partition->partitionStart, partition->cluster1Address, 512, sector) != 512 ||
        entry->FilenameLength < 1 || entry->FilenameLength > FATX_FILENAME_MAX || entry->FirstCluster > partition->clusterCount) {
        return false;
    }
    for (int i = 0; i < entry->FilenameLength; i++) {
        if (entry->Filename[i] < ' ' || entry->Filename[i] > '~') {
            return false;
        }
    }
    return true;
}

// Open drive C, E, F or G. Returns NULL if it doesn't exist or if it isn't a valid FATX partition.
FATXPartition* FATXOpenDrive(const uint8_t driveId, const char letter) {
    const uint64_t                 totalSectors = tsaHarddiskInfo[driveId].m_dwCountSectorsTotal;
    const uint64_t                 lba28End     = SECTOR_EXTEND + LBASIZE_137GB;
    XboxPartitionTable             table;
    const XboxPartitionTableEntry* entry;
    FATXPartition*                 partition;
    uint64_t                       start, size;

    switch (letter) {
    case 'C':
        return OpenFATXPartition(driveId, SECTOR_SYSTEM, SYSTEM_SIZE);
    case 'E':
        return OpenFATXPartition(driveId, SECTOR_STORE, (uint64_t)SECTORS_STORE * 512); // STORE_SIZE goes past the start of F:
    case 'F':
    case 'G':
        break;
    default:
        return NULL;
    }

    if (totalSectors <= SECTOR_EXTEND || BootIdeReadSector(driveId, &table, 0, 0, sizeof(table))) {
        return NULL;
    }

    if (FATXReadPartitionTable(driveId, &table)) {
        entry = &table.TableEntries[letter == 'F' ? 5 : 6];
        start = ((uint64_t)entry->LBAStart_high << 32) | entry->LBAStart;
        size  = ((uint64_t)entry->LBASize_high << 32) | entry->LBASize;
        if ((entry->Flags & PE_PARTFLAGS_IN_USE) == 0 || start < SECTOR_EXTEND || start >= totalSectors || size == 0) {
            return NULL;
        }
        return OpenFATXPartition(driveId, start, size * 512);
    }

    // No partition table. F: starts after E:. When the drive is bigger than 137GB, it either stops there, and G: may
    // take what remains, or it goes up to the end of the drive.
    if (letter == 'G') {
        return (totalSectors > lba28End) ? OpenFATXPartition(driveId, lba28End, (totalSectors - lba28End) * 512) : NULL;
    }

    if (totalSectors > lba28End) {
        partition = OpenFATXPartition(driveId, SECTOR_EXTEND, (uint64_t)LBASIZE_137GB * 512);
        if (partition == NULL || hasFATXSignature(driveId, lba28End) || hasFileInRoot(partition)) {
            return partition;
        }
        CloseFATXPartition(partition);
    }

    return OpenFATXPartition(driveId, SECTOR_EXTEND, (totalSectors - SECTOR_EXTEND) * 512);
}

bool FATXLoadFromDisk(FATXPartition* partition, FATXFILEINFO* fileinfo) {
    uint8_t  clusterData[partition->clusterSize];
    int      fileSize = fileinfo->fileSize;
    int      written;
    int      clusterId = fileinfo->clusterId;
    uint8_t* ptr;

    fileinfo->fileRead = 0;
    ptr                = fileinfo->buffer;

    // loop, outputting clusters
    while (clusterId != -1 && fileSize > 0) {
        // Load the cluster data
        if (LoadFATXCluster(partition, clusterId, clusterData) == false) {
            return false;
        }

        // Now, output it
        written = (fileSize <= partition->clusterSize) ? fileSize : partition->clusterSize;
        memcpy(ptr, clusterData, written);
        fileSize -= written;
        fileinfo->fileRead += written;
        ptr += written;

        // Find next cluster
        clusterId = getNextClusterInChain(partition, clusterId);
    }

    // check we actually found enough data
    if (fileSize != 0) {
#ifdef FATX_INFO
        printk("Hit end of cluster chain before file size was zero\n");
#endif
        return false;
    }
    return true;
}

int FATXFindFile(FATXPartition* partition, char* filename, int clusterId, FATXFILEINFO* fileinfo) {
    int i = 0;
#ifdef FATX_DEBUG
    VIDEO_ATTR = COLOR_GRAY;
    printk("FATXFindFile : %s\n", filename);
#endif

    // convert any '\' to '/' characters
    while (filename[i] != 0) {
        if (filename[i] == '\\') {
            filename[i] = '/';
        }
        i++;
    }

    // skip over any leading / characters
    i = 0;
    while ((filename[i] != 0) && (filename[i] == '/')) {
        i++;
    }

    return _FATXFindFile(partition, &filename[i], clusterId, fileinfo);
}

static int _FATXFindFile(FATXPartition* partition, char* filename, int clusterId, FATXFILEINFO* fileinfo) {
    uint8_t* curEntry;
    uint8_t  clusterData[partition->clusterSize];
    int      i = 0;
    int      endOfDirectory;
    uint32_t filenameSize;
    uint32_t flags;
    uint32_t entryClusterId;
    uint32_t fileSize;
    char     seekFilename[50];
    char     foundFilename[50];
    char*    slashPos;
    int      lookForDirectory = 0;
    int      lookForFile      = 0;

    // work out the filename we're looking for
    slashPos                  = strrchr0(filename, '/');
    if (slashPos == NULL) {
        // looking for file
        lookForFile = 1;

        // check seek filename size
        if (strlen(filename) > FATX_FILENAME_MAX) {
#ifdef FATX_INFO
            printk("Bad filename supplied (one leafname is too big)\n");
#endif
            return false;
        }

        // copy the filename to look for
        strcpy(seekFilename, filename);
    } else {
        // looking for directory
        lookForDirectory = 1;

        // check seek filename size
        if ((slashPos - filename) > FATX_FILENAME_MAX) {
#ifdef FATX_INFO
            printk("Bad filename supplied (one leafname is too big)\n");
#endif
            return false;
        }

        // copy the filename to look for
        memcpy(seekFilename, filename, slashPos - filename);
        seekFilename[slashPos - filename] = 0;
    }

#ifdef FATX_DEBUG
    VIDEO_ATTR = COLOR_GRAY;
    printk("_FATXFindFile : %s\n", filename);
#endif
    // OK, search through directory entries
    endOfDirectory = 0;
    while (clusterId != -1) {
        // load cluster data
        LoadFATXCluster(partition, clusterId, clusterData);

        // loop through it, outputing entries
        for (i = 0; i < partition->clusterSize / FATX_DIRECTORYENTRY_SIZE; i++) {
            // work out the currentEntry
            curEntry = clusterData + (i * FATX_DIRECTORYENTRY_SIZE);

            // first of all, check that it isn't an end of directory marker
            if (checkForLastDirectoryEntry(curEntry)) {
                endOfDirectory = 1;
                break;
            }

            // get the filename size
            filenameSize = curEntry[0];

            // check if file is deleted
            if (filenameSize == 0xE5) {
                continue;
            }

            // check size is OK
            if ((filenameSize < 1) || (filenameSize > FATX_FILENAME_MAX)) {
#ifdef FATX_INFO
                printk("Invalid filename size: %i\n", filenameSize);
#endif
                return false;
            }

            // extract the filename
            memset(foundFilename, 0, 50);
            memcpy(foundFilename, curEntry + 2, filenameSize);
            foundFilename[filenameSize] = 0;

            // get rest of data
            flags                       = curEntry[1];
            entryClusterId              = *((uint32_t*)(curEntry + 0x2c));
            fileSize                    = *((uint32_t*)(curEntry + 0x30));

            // is it what we're looking for...
            if (strlen(seekFilename) == strlen(foundFilename) && _strncasecmp(foundFilename, seekFilename, strlen(seekFilename)) == 0) {
                // if we're looking for a directory and found a directory
                if (lookForDirectory) {
                    if (flags & FATX_FILEATTR_DIRECTORY) {
                        return _FATXFindFile(partition, slashPos + 1, entryClusterId, fileinfo);
                    } else {
#ifdef FATX_INFO
                        printk("File not found\n");
#endif
                        return false;
                    }
                }

                // if we're looking for a file and found a file
                if (lookForFile) {
                    if (!(flags & FATX_FILEATTR_DIRECTORY)) {
                        fileinfo->clusterId = entryClusterId;
                        fileinfo->fileSize  = fileSize;
                        memset(fileinfo->filename, 0, sizeof(fileinfo->filename));
                        strcpy(fileinfo->filename, filename);
                        return true;
                    } else {
#ifdef FATX_INFO
                        printk("File not found %s\n", filename);
#endif
                        return false;
                    }
                }
            }
        }

        // have we hit the end of the directory yet?
        if (endOfDirectory) {
            break;
        }

        // Find next cluster
        clusterId = getNextClusterInChain(partition, clusterId);
    }

    // not found it!
#ifdef FATX_INFO
    printk("File not found\n");
#endif
    return false;
}

// Read the chain map entry of a cluster, as it is on disk. Its sector is in chainMapCache afterwards.
static bool readRawChainMapEntry(FATXPartition* partition, const uint32_t clusterId, uint32_t* entry) {
    const uint32_t offset = clusterId * partition->chainMapEntrySize;
    const uint32_t sector = offset / 512;

    if (clusterId < 1 || clusterId > partition->clusterCount) {
        return false;
    }

    if (sector != partition->chainMapSector) {
        partition->chainMapSector = FATX_NO_CHAINMAP_SECTOR;
        if (FATXRawRead(partition->nDriveIndex, partition->partitionStart, FATX_PARTITION_HEADERSIZE + (uint64_t)sector * 512, 512, partition->chainMapCache) != 512) {
            return false;
        }
        partition->chainMapSector = sector;
    }

    if (partition->chainMapEntrySize == 2) {
        *entry = *(uint16_t*)&partition->chainMapCache[offset % 512];
    } else {
        *entry = *(uint32_t*)&partition->chainMapCache[offset % 512];
    }

    return true;
}

// Read the chain map entry of a cluster. next is -1 at the end of the chain, or if the entry isn't valid.
static bool readChainMapEntry(FATXPartition* partition, const uint32_t clusterId, int* next) {
    uint32_t entry;

    *next = -1;

    if (readRawChainMapEntry(partition, clusterId, &entry) == false) {
        return false;
    }

    // Anything else is an end of chain marker, or a damaged chain.
    if (entry >= 1 && entry <= partition->clusterCount) {
        *next = entry;
    }

    return true;
}

static uint32_t getNextClusterInChain(FATXPartition* partition, const int clusterId) {
    int nextClusterId;

    if (readChainMapEntry(partition, clusterId, &nextClusterId) == false) {
        VIDEO_ATTR = COLOR_LIGHT_GRAY;
        printk("getNextClusterInChain : Unable to read chain map entry of cluster %i\n", clusterId);
    }

    return nextClusterId;
}

static bool LoadFATXCluster(const FATXPartition* partition, const int clusterId, uint8_t* clusterData) {
    uint64_t clusterAddress;

    if (clusterId >= 1 && clusterId <= partition->clusterCount) {
        // work out the address of the cluster
        clusterAddress = partition->cluster1Address + ((uint64_t)(clusterId - 1) * partition->clusterSize);

        // Now, load it
        if (FATXRawRead(partition->nDriveIndex, partition->partitionStart, clusterAddress, partition->clusterSize, clusterData) == partition->clusterSize) {
            return true;
        }
    }

    printk("LoadFATXCluster : Out of data while reading cluster %i\n", clusterId);
    memset(clusterData, 0xff, partition->clusterSize); // Reads as an empty folder
    return false;
}


static int FATXRawRead(const uint8_t driveId, uint64_t sector, uint64_t byte_offset, int byte_len, uint8_t* buf) {
    int byte_read = 0;

    if (driveId >= FATX_FIRST_USB_DRIVE) {
        return UsbStorageReadBytes(driveId - FATX_FIRST_USB_DRIVE, sector * 512 + byte_offset, byte_len, buf) == 0 ? byte_len : 0;
    }

    sector += byte_offset / 512;
    byte_offset %= 512;

    while (byte_len) {
        int nThisTime = 512;

        if (byte_len < 512) {
            nThisTime = byte_len;
        }

        if (byte_offset) {
            if (BootIdeReadSector(driveId, buf, sector, 0, 512)) {
                VIDEO_ATTR = COLOR_LIGHT_GRAY;
                printk("Unable to get first sector\n");
                return false;
            }
            buf += nThisTime - byte_offset;
            byte_len -= nThisTime - byte_offset;
            byte_read += nThisTime - byte_offset;
            byte_offset = 0;
        } else {
            if (BootIdeReadSector(driveId, buf, sector, 0, nThisTime)) {
                VIDEO_ATTR = COLOR_LIGHT_GRAY;
                printk("Unable to get first sector\n");
                return false;
            }
            buf += nThisTime;
            byte_len -= nThisTime;
            byte_read += nThisTime;
        }
        sector++;
    }
    return byte_read;
}

void CloseFATXPartition(FATXPartition* partition) {
    if (partition != NULL) {
        free(partition);
        partition = NULL;
    }
}

static void FATXCreateDirectoryEntry(uint8_t* buffer, const char* entryName, uint32_t entryNumber, uint32_t cluster) {
    uint32_t     offset   = entryNumber * 0x40;

    FATXDIRINFO* dirEntry = (FATXDIRINFO*)&buffer[offset];
    memset(&buffer[offset], 0xff, 0x40);

    dirEntry->FilenameLength = strlen(entryName);
    strncpy(dirEntry->Filename, entryName, 42);
    if (dirEntry->FilenameLength < 42) {
        // Terminate it.
        dirEntry->Filename[dirEntry->FilenameLength] = 0xFF;
    }
    dirEntry->Attrib       = FATX_FILEATTR_DIRECTORY;
    dirEntry->FirstCluster = cluster;
    dirEntry->FileSize     = 0;
    dirEntry->UpdateTime   = 0x5153;
    dirEntry->CreationTime = 0x5153;
    dirEntry->AccessTime   = 0x5153;
    dirEntry->UpdateDate   = 0x0442;
    dirEntry->CreationDate = 0x0442;
    dirEntry->AccessDate   = 0x0442;

    return; // buffer is updated, ready to be written on HDD.
}

// Writing files. Ported from XBpartitioner's FatxWriter.
//
// Every change reaches the disk in an order that a power cut can't break: a file's data, then its chain map entries,
// then its folder entry. At worst, some clusters are marked as used without belonging to a file.

// Last cluster that is entirely inside the partition. clusterCount doesn't leave out the header and the chain map, so
// the last few clusters it counts are past the end.
static uint32_t lastUsableCluster(const FATXPartition* partition) {
    if (partition->partitionSize <= partition->cluster1Address) {
        return 0;
    }
    return (partition->partitionSize - partition->cluster1Address) / partition->clusterSize;
}

static uint64_t clusterOffset(const FATXPartition* partition, const uint32_t clusterId) {
    return partition->cluster1Address + (uint64_t)(clusterId - 1) * partition->clusterSize;
}

// offset is in bytes from the start of the partition. It's a multiple of 512, and length too.
static bool writePartition(const FATXPartition* partition, const uint64_t offset, const uint8_t* data, const uint32_t length) {
    if (offset + length > partition->partitionSize) {
        return false;
    }
    if (partition->nDriveIndex >= FATX_FIRST_USB_DRIVE) {
        return UsbStorageWriteBytes(partition->nDriveIndex - FATX_FIRST_USB_DRIVE, partition->partitionStart * 512 + offset, length, data) == 0;
    }
    for (uint32_t i = 0; i < length; i += 512) {
        if (BootIdeWriteSector(partition->nDriveIndex, &data[i], partition->partitionStart + (offset + i) / 512, DEFAULT_WRITE_RETRY)) {
            return false;
        }
    }
    return true;
}

static bool flushPartition(const FATXPartition* partition) {
    if (partition->nDriveIndex >= FATX_FIRST_USB_DRIVE) {
        return UsbStorageFlush(partition->nDriveIndex - FATX_FIRST_USB_DRIVE) == 0;
    }
    return BootIdeFlushCache(partition->nDriveIndex) == 0;
}

static bool writeChainMapEntry(FATXPartition* partition, const uint32_t clusterId, const uint32_t entry) {
    const uint32_t offset = clusterId * partition->chainMapEntrySize;
    uint32_t       oldEntry;

    // Also loads the sector in the cache.
    if (readRawChainMapEntry(partition, clusterId, &oldEntry) == false) {
        return false;
    }

    if (partition->chainMapEntrySize == 2) {
        *(uint16_t*)&partition->chainMapCache[offset % 512] = entry;
    } else {
        *(uint32_t*)&partition->chainMapCache[offset % 512] = entry;
    }

    if (writePartition(partition, FATX_PARTITION_HEADERSIZE + (uint64_t)(offset / 512) * 512, partition->chainMapCache, 512) == false) {
        partition->chainMapSector = FATX_NO_CHAINMAP_SECTOR; // No idea what's on the disk now.
        return false;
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

static void freeClusterChain(FATXPartition* partition, const uint32_t firstCluster) {
    int clusterId = firstCluster;
    int next;

    // The entry is free once it was visited, so a chain that loops ends too.
    while (clusterId != -1 && readChainMapEntry(partition, clusterId, &next) && writeChainMapEntry(partition, clusterId, FATX_CHAINMAP_FREE)) {
        clusterId = next;
    }
}

// Write one folder entry. It never crosses a sector, so it's written whole or not at all.
static bool writeFolderEntry(const FATXPartition* partition, const uint64_t offset, const void* entry) {
    uint8_t sector[512];

    if (FATXRawRead(partition->nDriveIndex, partition->partitionStart, offset - offset % 512, 512, sector) != 512) {
        return false;
    }
    memcpy(&sector[offset % 512], entry, FATX_DIRECTORYENTRY_SIZE);
    return writePartition(partition, offset - offset % 512, sector, 512) && flushPartition(partition);
}

typedef struct {
    bool        found; // There's an entry of that name: entry and entryOffset are set
    FATXDIRINFO entry;
    uint64_t    entryOffset;
    uint64_t    freeOffset;  // Where a new entry can go, 0 if the folder is full
    bool        freeIsEnd;   // The free entry is the one that ends the folder
    uint32_t    lastCluster; // Of the folder
} FolderSearch;

// Look for a name in a folder, and for room for a new entry.
static bool searchFolder(FATXPartition* partition, const int folderCluster, const char* name, FolderSearch* search) {
    uint8_t  sector[512];
    uint32_t mapEntry;
    int      clusterId = folderCluster;

    memset(search, 0, sizeof(FolderSearch));

    // A folder without a chain map entry means that the chain map isn't where we think it is, or that it's damaged.
    if (readRawChainMapEntry(partition, folderCluster, &mapEntry) == false || mapEntry == FATX_CHAINMAP_FREE) {
        return false;
    }

    for (uint32_t seen = 0; clusterId != -1; seen += partition->clusterSize / FATX_DIRECTORYENTRY_SIZE) {
        if (seen >= FATX_MAX_FILES_FOLDER || clusterId > lastUsableCluster(partition)) {
            return false; // The chain loops or is damaged
        }
        search->lastCluster = clusterId;

        for (uint32_t i = 0; i < partition->clusterSize; i += FATX_DIRECTORYENTRY_SIZE) {
            const uint64_t     offset = clusterOffset(partition, clusterId) + i;
            const FATXDIRINFO* info   = (const FATXDIRINFO*)&sector[i % 512];

            if (i % 512 == 0 && FATXRawRead(partition->nDriveIndex, partition->partitionStart, offset, 512, sector) != 512) {
                return false;
            }

            if (checkForLastDirectoryEntry((const uint8_t*)info)) {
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
            } else if (info->FilenameLength == strlen(name) && _strncasecmp(info->Filename, name, info->FilenameLength) == 0) {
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

    if (written && flushPartition(partition) && writeChainMapEntry(partition, clusterId, FATX_CHAINMAP_END) && flushPartition(partition)) {
        return clusterId;
    }
    return 0;
}

static bool addFolderEntry(FATXPartition* partition, const FolderSearch* search, const void* entry) {
    uint8_t  endEntry[FATX_DIRECTORYENTRY_SIZE];
    uint64_t offset     = search->freeOffset;
    uint32_t newCluster = 0;

    if (offset == 0) {
        // The folder is full, give it one more cluster.
        newCluster = makeFolderCluster(partition);
        if (newCluster == 0) {
            return false;
        }
        if (writeChainMapEntry(partition, search->lastCluster, newCluster) == false || flushPartition(partition) == false) {
            return false;
        }
        offset = clusterOffset(partition, newCluster);
    } else if (search->freeIsEnd && (offset + FATX_DIRECTORYENTRY_SIZE - partition->cluster1Address) % partition->clusterSize != 0) {
        // The next entry ends the folder now. What's in there may be old data.
        memset(endEntry, 0xff, sizeof(endEntry));
        if (writeFolderEntry(partition, offset + FATX_DIRECTORYENTRY_SIZE, endEntry) == false) {
            return false;
        }
    }

    return writeFolderEntry(partition, offset, entry);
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

int FATXFind(FATXPartition* partition, int folderCluster, const char* name, DirEntry* result) {
    FolderSearch search;

    if (searchFolder(partition, folderCluster, name, &search) == false) {
        return -1;
    }
    memset(result, 0, sizeof(*result));
    if (search.found) {
        memcpy(result->name, search.entry.Filename, search.entry.FilenameLength);
        result->isDirectory = (search.entry.Attrib & FATX_FILEATTR_DIRECTORY) != 0;
        result->start       = search.entry.FirstCluster;
        result->size        = search.entry.FileSize;
    }
    return search.found;
}

// Create a folder. Returns its first cluster, also if it already exists, or -1 if it fails.
int FATXMakeDir(FATXPartition* partition, int parentCluster, const char* name) {
    uint8_t      entry[FATX_DIRECTORYENTRY_SIZE];
    FolderSearch search;
    uint32_t     clusterId;

    if (partition == NULL || canWriteName(partition, name) == false || searchFolder(partition, parentCluster, name, &search) == false) {
        return -1;
    }
    if (search.found) {
        return (search.entry.Attrib & FATX_FILEATTR_DIRECTORY) ? search.entry.FirstCluster : -1;
    }

    clusterId = makeFolderCluster(partition);
    if (clusterId == 0) {
        return -1;
    }

    FATXCreateDirectoryEntry(entry, name, 0, clusterId);
    return addFolderEntry(partition, &search, entry) ? clusterId : -1;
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

        if (next == 0 || writeChainMapEntry(partition, clusterId, next) == false) {
            freeClusterChain(partition, firstCluster);
            return 0;
        }
        clusterId = next;
    }
    if (flushPartition(partition) == false) {
        freeClusterChain(partition, firstCluster);
        return 0;
    }
    return firstCluster;
}

// Create a file, or replace its content. The old content stays until the new one is entirely on the disk.
bool FATXWriteFileFrom(FATXPartition* partition, int folderCluster, const char* name, const FileSource* source, uint32_t size) {
    uint8_t      entry[FATX_DIRECTORYENTRY_SIZE];
    FATXDIRINFO* info = (FATXDIRINFO*)entry;
    FolderSearch search;
    uint32_t     firstCluster = 0;
    bool         result;

    if (partition == NULL || canWriteName(partition, name) == false || searchFolder(partition, folderCluster, name, &search) == false) {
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

    if (search.found) {
        memcpy(entry, &search.entry, sizeof(entry));
        info->FirstCluster = firstCluster;
        info->FileSize     = size;
        result             = writeFolderEntry(partition, search.entryOffset, entry);
    } else {
        FATXCreateDirectoryEntry(entry, name, 0, firstCluster);
        info->Attrib   = 0;
        info->FileSize = size;
        result         = addFolderEntry(partition, &search, entry);
    }

    // If it failed, the entry may be on the disk or not. Keep the clusters of both versions, lost space is harmless.
    if (result && search.found && search.entry.FirstCluster != 0) {
        freeClusterChain(partition, search.entry.FirstCluster);
        flushPartition(partition);
    }
    return result;
}

bool FATXWriteFile(FATXPartition* partition, int folderCluster, const char* name, const uint8_t* data, uint32_t size) {
    const FileSource source = {.read = readFromMemory, .context = &data};

    return size != 0 && FATXWriteFileFrom(partition, folderCluster, name, &source, size);
}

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
        if (next < 1 || next > partition->clusterCount ||
            FATXRawRead(partition->nDriveIndex, partition->partitionStart, clusterOffset(partition, next) + inCluster, part, buffer) != part) {
            return false;
        }
        position->cluster = next;
        position->offset += part;
        buffer += part;
        length -= part;
    }
    return true;
}

bool FATXDelete(FATXPartition* partition, int folderCluster, const DirEntry* file) {
    FolderSearch search;
    DirEntry     content;

    if (canWrite(partition) == false || searchFolder(partition, folderCluster, file->name, &search) == false || search.found == false) {
        return false;
    }
    if (search.entry.FirstCluster != file->start || ((search.entry.Attrib & FATX_FILEATTR_DIRECTORY) != 0) != file->isDirectory) {
        return false; // Another one of the same name
    }
    if (file->isDirectory && (file->start <= FATX_ROOT_FAT_CLUSTER || FATXReadDir(partition, file->start, &content, 1) != 0)) {
        return false;
    }

    search.entry.FilenameLength = FATX_DELETED_ENTRY;
    if (writeFolderEntry(partition, search.entryOffset, &search.entry) == false) {
        return false;
    }
    // It's gone, whatever happens now.
    if (file->start != 0) {
        freeClusterChain(partition, file->start);
        flushPartition(partition);
    }
    return true;
}

bool FATXSetBRFR(const uint8_t driveId) {
    uint8_t  buffer[512];
    uint32_t counter;

    memset(buffer, 0, 512);
    for (counter = 1; counter < 1024; counter++) {                               // Set first 512KB of HDD to 0x00.
        if (BootIdeWriteSector(driveId, buffer, counter, DEFAULT_WRITE_RETRY)) { // 512KB = 1024 sectors.
            printk("\nFATXSetBRFR: Write error, sector %u   ", counter);
            cromwellWarning();
            return false;
        }
    }

    sprintf((char*)buffer, "BRFR");

    // Write "BRFR" string and number of boots(0) at absolute offset 0x600
    if (BootIdeWriteSector(driveId, buffer, 3, DEFAULT_WRITE_RETRY)) {
        printk("\nFATXSetBRFR: Write error, sector %u   ", 3);
        cromwellWarning();
        return false;
    }

    tsaHarddiskInfo[driveId].m_enumDriveType = EDT_XBOXFS;
    return true;
}

// Partition table. There are two copies of it:
// - Sector 0, for most BIOSes.
// - The end of the drive, the only one BIOSes with the Titan patch use. It's the last sector or, on drives with 4KB
//   physical sectors, the first sector of the last 4KB block. XBpartitioner and FATXplorer keep their backup there.

static bool isDriveWith4KSectors(const uint8_t driveId) {
    return tsaHarddiskInfo[driveId].m_dwPhysicalSectorSize >= 4096;
}

// Returns 0 if the drive only has room for the standard partitions
static uint64_t endTableSector(const uint8_t driveId) {
    const uint64_t totalSectors = tsaHarddiskInfo[driveId].m_dwCountSectorsTotal;

    if (totalSectors < SECTOR_EXTEND + SECTORS_PER_4KB) {
        return 0;
    }
    return isDriveWith4KSectors(driveId) ? (totalSectors & ~(uint64_t)(SECTORS_PER_4KB - 1)) - SECTORS_PER_4KB : totalSectors - 1;
}

uint64_t FATXGetUsableEnd(const uint8_t driveId) {
    const uint64_t tableSector = endTableSector(driveId);

    return (tableSector != 0 ? tableSector : tsaHarddiskInfo[driveId].m_dwCountSectorsTotal) & ~(uint64_t)(SECTORS_PER_4KB - 1);
}

static bool hasTableMagic(const XboxPartitionTable* table) {
    return memcmp(table->Magic, LBA48_Partition_Table_Magic, LBA48_Partition_Table_Magic_Size) == 0;
}

static uint64_t entryStart(const XboxPartitionTableEntry* entry) {
    return ((uint64_t)entry->LBAStart_high << 32) | entry->LBAStart;
}

static uint64_t entrySize(const XboxPartitionTableEntry* entry) {
    return ((uint64_t)entry->LBASize_high << 32) | entry->LBASize;
}

static bool isEntryInUse(const XboxPartitionTableEntry* entry) {
    return (entry->Flags & PE_PARTFLAGS_IN_USE) != 0;
}

static bool isSectorInPartition(const XboxPartitionTable* table, const uint64_t sector) {
    for (int i = 0; i < XboxPartitionTableEntryCount; i++) {
        const XboxPartitionTableEntry* entry = &table->TableEntries[i];

        if (isEntryInUse(entry) && sector >= entryStart(entry) && sector - entryStart(entry) < entrySize(entry)) {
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
        const uint64_t                 start = entryStart(entry), end = start + entrySize(entry);

        if (isEntryInUse(entry) == false) {
            continue;
        }
        if (end <= start || start < SECTOR_CACHE1 || end > tsaHarddiskInfo[driveId].m_dwCountSectorsTotal) {
            return false;
        }
        for (int j = i + 1; j < XboxPartitionTableEntryCount; j++) {
            const XboxPartitionTableEntry* other = &table->TableEntries[j];

            if (isEntryInUse(other) && start < entryStart(other) + entrySize(other) && entryStart(other) < end) {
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

    return partition >= FATX_FIRST_EXTENDED_PARTITION && partition < XboxPartitionTableEntryCount && isEntryInUse(entry) && entrySize(entry) != 0 &&
           entryStart(entry) >= SECTOR_EXTEND && entryStart(entry) + entrySize(entry) <= tsaHarddiskInfo[driveId].m_dwCountSectorsTotal;
}

char FATXGetExtendedLetter(const uint8_t partition) {
    return 'F' + partition - FATX_FIRST_EXTENDED_PARTITION;
}

bool FATXCheckMBR(const uint8_t driveId) {
    XboxPartitionTable table;

    return FATXReadPartitionTable(driveId, &table);
}

bool FATXCheckFATXMagic(const uint8_t driveId) {
    uint8_t ba[512];
    if (BootIdeReadSector(driveId, &ba[0], 0x03, 0, 512)) {
        printk("\n\n\nFATXCheckFATXMagic : Unable to read MBR sector\n");
        return false;
    }

    if ((ba[0] == 'B') && (ba[1] == 'R') && (ba[2] == 'F') && (ba[3] == 'R')) {
        tsaHarddiskInfo[driveId].m_enumDriveType = EDT_XBOXFS;
    }

    return true;
}

static bool writeTable(const uint8_t driveId, const uint64_t sector, const XboxPartitionTable* table) {
    if (BootIdeWriteSector(driveId, table, sector, DEFAULT_WRITE_RETRY)) {
        printk("\nFATXSetMBR: Write error, sector %u   ", (uint32_t)sector);
        cromwellWarning();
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

    tsaHarddiskInfo[driveId].m_fHasPartitionTable = 1;
    return true;
}

void FATXSetInitMBR(const uint8_t driveId) {
    FATXSetMBR(driveId, &BackupPartTbl);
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
    cromwellWarning();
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
        cromwellWarning();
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
        cromwellSuccess();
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
    return tsaHarddiskInfo[driveId].m_enumDriveType == EDT_XBOXFS || FATXSetBRFR(driveId);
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

static bool writeFolder(const FormatParams* params, const uint32_t cluster, const uint8_t* data) {
    return writeSectors(params->driveId, firstClusterSector(params) + (cluster - FATX_ROOT_FAT_CLUSTER) * params->clusterSize, data, 1);
}

static bool writeDefaultFolders(const FormatParams* params) {
    uint8_t sector[512];

    memset(sector, 0xff, sizeof(sector));
    FATXCreateDirectoryEntry(sector, "TDATA", 0, CLUSTER_TDATA);
    FATXCreateDirectoryEntry(sector, "UDATA", 1, CLUSTER_UDATA);
    FATXCreateDirectoryEntry(sector, "CACHE", 2, CLUSTER_CACHE);
    if (writeFolder(params, FATX_ROOT_FAT_CLUSTER, sector) == false) {
        return false;
    }

    memset(sector, 0x00, sizeof(sector));
    FATXCreateDirectoryEntry(sector, "FFFE0000", 0, CLUSTER_TDATA_FFFE0000);
    if (writeFolder(params, CLUSTER_TDATA, sector) == false) {
        return false;
    }

    memset(sector, 0x00, sizeof(sector));
    FATXCreateDirectoryEntry(sector, "Music", 0, CLUSTER_UDATA_MUSIC);
    return writeFolder(params, CLUSTER_UDATA, sector);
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

    if (tsaHarddiskInfo[driveId].m_fHasPartitionTable != 1) {
        memcpy(&table, &BackupPartTbl, sizeof(table));
    } else if (FATXReadPartitionTable(driveId, &table) == false) {
        VIDEO_ATTR = COLOR_RED;
        printk("\n\1                Unable to read Partition Table sector");
        cromwellWarning();
        return false;
    }

    // This one replaces the ones that were in the same place
    for (int i = FATX_FIRST_EXTENDED_PARTITION; i < XboxPartitionTableEntryCount; i++) {
        const XboxPartitionTableEntry* other = &table.TableEntries[i];

        if (i != partition && lbaStart < entryStart(other) + entrySize(other) && entryStart(other) < lbaStart + lbaSize) {
            table.TableEntries[i] = BackupPartTbl.TableEntries[i];
        }
    }

    printk("\n\n\nWriting partition table in MBR.   ");
    entry->Flags         = PE_PARTFLAGS_IN_USE;
    entry->LBAStart      = (uint32_t)(lbaStart & LBA_LOWER_BITS);
    entry->LBAStart_high = (uint16_t)((lbaStart >> 32) & LBA_HIGHER_BITS);
    entry->LBASize       = (uint32_t)(lbaSize & LBA_LOWER_BITS);
    entry->LBASize_high  = (uint16_t)((lbaSize >> 32) & LBA_HIGHER_BITS);
    if (FATXSetMBR(driveId, &table) == false) {
        return false;
    }
    cromwellSuccess();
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
        cromwellWarning();
        return;
    }

    if (firstClusterSector(&params) - lbaStart + params.clearSize > lbaSize) {
        VIDEO_ATTR = COLOR_RED;
        printk("\n\1                Partition is too small");
        cromwellWarning();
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
        cromwellWarning();
        return;
    }
    formatExtendedDrive(driveId, partition, entryStart(&table.TableEntries[partition]), entrySize(&table.TableEntries[partition]), true);
}
