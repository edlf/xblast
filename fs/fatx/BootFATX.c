// Functions for processing FATX partitions
// (c) 2001 Andrew de Quincey

#include "BootFATX.h"
#include "BootIde.h"
#include "Gentoox.h"
#include "boot.h"
#include "cromwell.h"
#include "sortHelpers.h"
#include "stdlib.h"
#include "string.h"

#undef FATX_DEBUG

#define FATX_NO_CHAINMAP_SECTOR 0xffffffff

// Chain map entries. The end marker is cut to 16 bits on small partitions.
#define FATX_CHAINMAP_FREE 0
#define FATX_CHAINMAP_END  0xffffffff

// FilenameLength of a deleted file
#define FATX_DELETED_ENTRY 0xE5

// #define FATX_INFO

XboxPartitionTable BackupPartTbl =
    {
        {'*', '*', '*', '*', 'P', 'A', 'R', 'T', 'I', 'N', 'F', 'O', '*', '*', '*', '*'},
        {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},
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

unsigned int CalculateClusterSize(const uint64_t lba_size) {
    uint32_t clusterSize = 16;
    uint64_t compare     = 0x20000000;
    while (lba_size > compare) {
        compare     = compare * 2;
        clusterSize = clusterSize * 2;
    }
    return clusterSize;
}

static bool readChainMapEntry(FATXPartition *partition, const uint32_t clusterId, int *next);

bool        checkForLastDirectoryEntry(const unsigned char *entry) {
    // if the filename length byte is 0 or 0xff, this is the last entry
    if ((entry[0] == 0xff) || (entry[0] == 0)) {
        return true;
    }

    // wasn't last entry
    return false;
}

int FATXListDir(FATXPartition *partition, int clusterId, char **res, int reslen, char *prefix) {
    unsigned char *curEntry;
    unsigned char  clusterData[partition->clusterSize];
    char          *tempSortPtr;
    int            i = 0;
    int            c = 0;
    int            sortResult;
    uint32_t       filenameSize;
    int            sortNotOver = 1;

    while (clusterId != -1) {
        // load cluster data
        LoadFATXCluster(partition, clusterId, clusterData);

        // loop through it, outputing entries
        for (i = 0; i < partition->clusterSize / FATX_DIRECTORYENTRY_SIZE; i++) {
            // work out the currentEntry
            curEntry = clusterData + (i * FATX_DIRECTORYENTRY_SIZE);

            // first of all, check that it isn't an end of directory marker
            if (checkForLastDirectoryEntry(curEntry)) {
                goto exit;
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
                printk("     Invalid filename size: %i\n", filenameSize);
#endif
                continue;
            }

            res[c] = malloc(filenameSize + 1 + strlen(prefix));
            strcpy(res[c], prefix);
            memcpy(res[c] + strlen(prefix), curEntry + 2, filenameSize);
            res[c][filenameSize + strlen(prefix)] = '\0';

            c++;
            if (c >= reslen) {
                goto exit;
            }
        }
        // Find next cluster
        clusterId = getNextClusterInChain(partition, clusterId);
    }

    // place quicksort here.

    // TODO: Freakin bubble sort for now... Just to test "strcmpbynum" function
exit:
    printk("\n\n");
    while (sortNotOver && c >= 2) {
        sortNotOver = 0;
        for (i = 0; i < (c - 1); i++) {
            sortResult = strcmpbynum(res[i], res[i + 1]);

            if (sortResult > 0) {
                sortNotOver++;
                tempSortPtr = res[i];
                res[i]      = res[i + 1];
                res[i + 1]  = tempSortPtr;
            }
        }
    }

    return c;
}

// List the files and folders of a folder, in the order they are on disk. Returns how many, or -1 if it can't be read.
int FATXReadDir(FATXPartition *partition, uint32_t clusterId, DirEntry *entries, int maxEntries) {
    const int      entriesPerCluster = partition->clusterSize / FATX_DIRECTORYENTRY_SIZE;
    unsigned char *clusterData       = malloc(partition->clusterSize);
    int            count             = 0;
    int            nextClusterId     = clusterId;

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
            const FATXDIRINFO *info = (const FATXDIRINFO *)(clusterData + i * FATX_DIRECTORYENTRY_SIZE);

            if (checkForLastDirectoryEntry((const unsigned char *)info) || count >= maxEntries) {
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

int FATXFindDir(FATXPartition *partition, int clusterId, char *dir) {
    unsigned char *curEntry;
    unsigned char  clusterData[partition->clusterSize];
    int            i = 0;
    uint32_t       filenameSize;
    uint32_t       flags;
    uint32_t       entryClusterId;
    char           foundFilename[50];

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
            entryClusterId              = *((uint32_t *)(curEntry + 0x2c));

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

bool LoadFATXFile(FATXPartition *partition, char *filename, FATXFILEINFO *fileinfo) {
    if (partition == NULL) {
        VIDEO_ATTR = 0xffe8e8e8;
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

void PrintFATXPartitionTable(const unsigned char driveId) {
    FATXPartition *partition = NULL;
    FATXFILEINFO   fileinfo;

    VIDEO_ATTR = 0xffe8e8e8;
    printk("FATX Partition Table:\n");
    memset(&fileinfo, 0, sizeof(FATXFILEINFO));

    if (hasFATXSignature(driveId, SECTOR_SYSTEM)) {
        VIDEO_ATTR = 0xffe8e8e8;
        printk("Partition SYSTEM\n");
        partition = OpenFATXPartition(driveId, SECTOR_SYSTEM, SYSTEM_SIZE);
        if (partition == NULL) {
            VIDEO_ATTR = 0xffe8e8e8;
            printk("PrintFAXPartitionTable : error on opening STORE\n");
        } else {
            DumpFATXTree(partition);
        }
    }

    VIDEO_ATTR = 0xffc8c8c8;
}

bool hasFATXSignature(const unsigned char driveId, const uint64_t block) {
    unsigned char ba[512];

    if (BootIdeReadSector(driveId, &ba[0], block, 0, 512)) {
        VIDEO_ATTR = 0xffe8e8e8;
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

FATXPartition *OpenFATXPartition(const unsigned char driveId, uint64_t partitionOffset, uint64_t partitionSize) {
    unsigned char  partitionInfo[FATX_PARTITION_HEADERSIZE];
    FATXPartition *partition;
    int            readSize;
    unsigned int   chainTableSize;
    uint32_t       sectorsPerCluster;
    unsigned int   clusterShift = 9;

#ifdef FATX_DEBUG
    printk("OpenFATXPartition : Read partition header\n");
#endif
    // load the partition header
    readSize = FATXRawRead(driveId, partitionOffset, 0, FATX_PARTITION_HEADERSIZE, (unsigned char *)&partitionInfo);

    if (readSize != FATX_PARTITION_HEADERSIZE) {
        VIDEO_ATTR = 0xffe8e8e8;
#ifdef FATX_INFO
        printk("OpenFATXPartition : Out of data while reading partition header\n");
#endif
        return NULL;
    }

    // check the magic
    if (*((uint32_t *)&partitionInfo) != FATX_PARTITION_MAGIC) {
        VIDEO_ATTR = 0xffe8e8e8;
#ifdef FATX_INFO
        printk("OpenFATXPartition : No FATX partition found at requested offset\n");
#endif
        return NULL;
    }

    // Cluster size is a power of 2. It goes from 16KB up to 512KB on huge partitions.
    sectorsPerCluster = ((PARTITIONHEADER *)partitionInfo)->clusterSize;
    if (sectorsPerCluster == 0 || sectorsPerCluster > 1024 || (sectorsPerCluster & (sectorsPerCluster - 1))) {
#ifdef FATX_INFO
        printk("OpenFATXPartition : Invalid cluster size\n");
#endif
        return NULL;
    }
    while (sectorsPerCluster > 1) {
        sectorsPerCluster >>= 1;
        clusterShift++;
    }
    if ((partitionSize >> clusterShift) == 0 || (partitionSize >> clusterShift) > 0x0ffffff0) {
        return NULL;
    }

#ifdef FATX_DEBUG
    printk("OpenFATXPartition : Allocating Partition struct\n");
#endif
    // make up new structure
    partition = (FATXPartition *)malloc(sizeof(FATXPartition));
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
    partition->chainMapEntrySize = (partition->clusterCount >= 0xfff4) ? 4 : 2;
    partition->chainMapSector    = FATX_NO_CHAINMAP_SECTOR;

    // Now, work out the size of the cluster chain map table
    // Clusters are counted from 1, entry 0 isn't used.
    chainTableSize               = (partition->clusterCount + 1) * partition->chainMapEntrySize;
    if (chainTableSize % FATX_CHAINTABLE_BLOCKSIZE) {
        // round up to nearest FATX_CHAINTABLE_BLOCKSIZE bytes
        chainTableSize = ((chainTableSize / FATX_CHAINTABLE_BLOCKSIZE) + 1) * FATX_CHAINTABLE_BLOCKSIZE;
    }

#ifdef FATX_DEBUG
    printk("Part stats : CL Count    %d \n", partition->clusterCount);
    printk("Part stats : CL Size    %d \n", partition->clusterSize);
    printk("Part stats : CM Size    %d \n", partition->chainMapEntrySize);
    printk("Part stats : Table Size    %d \n", chainTableSize);
    printk("Part stats : Part Size    %d \n", partition->partitionSize);
#endif

    partition->cluster1Address = ((FATX_PARTITION_HEADERSIZE + chainTableSize));

    return partition;
}

// Does the root folder start with something that looks like a file or a folder?
static bool hasFileInRoot(FATXPartition *partition) {
    unsigned char      sector[512];
    const FATXDIRINFO *entry = (const FATXDIRINFO *)sector;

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
FATXPartition *FATXOpenDrive(const unsigned char driveId, const char letter) {
    const uint64_t                 totalSectors = tsaHarddiskInfo[driveId].m_dwCountSectorsTotal;
    const uint64_t                 lba28End     = SECTOR_EXTEND + LBASIZE_137GB;
    unsigned char                  buffer[512];
    const XboxPartitionTable      *table = (const XboxPartitionTable *)buffer;
    const XboxPartitionTableEntry *entry;
    FATXPartition                 *partition;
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

    if (totalSectors <= SECTOR_EXTEND || BootIdeReadSector(driveId, buffer, 0, 0, 512)) {
        return NULL;
    }

    if (memcmp(table->Magic, LBA48_Partition_Table_Magic, LBA48_Partition_Table_Magic_Size) == 0) {
        entry = &table->TableEntries[letter == 'F' ? 5 : 6];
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

void DumpFATXTree(FATXPartition *partition) {
    // OK, start off the recursion at the root FAT
    _DumpFATXTree(partition, FATX_ROOT_FAT_CLUSTER, 0);
}

void _DumpFATXTree(FATXPartition *partition, int clusterId, int nesting) {
    int            endOfDirectory;
    unsigned char *curEntry;
    unsigned char  clusterData[partition->clusterSize];
    int            i;
    char           filename[50];
    uint32_t       filenameSize;
    uint32_t       fileSize;
    uint32_t       entryClusterId;
    unsigned char  flags;
    char           flagsStr[5];

    // OK, output all the directory entries
    endOfDirectory = 0;
    while (clusterId != -1) {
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
                VIDEO_ATTR = 0xffe8e8e8;
                printk("_DumpFATXTree : Invalid filename size: %i\n", filenameSize);
            }

            // extract the filename
            memset(filename, 0, 50);
            memcpy(filename, curEntry + 2, filenameSize);
            filename[filenameSize] = 0;

            // get rest of data
            flags                  = curEntry[1];
            entryClusterId         = *((uint32_t *)(curEntry + 0x2c));
            fileSize               = *((uint32_t *)(curEntry + 0x30));

            // wipe fileSize
            if (flags & FATX_FILEATTR_DIRECTORY) {
                fileSize = 0;
            }

            // zap flagsStr
            strcpy(flagsStr, "    ");

            // work out other flags
            if (flags & FATX_FILEATTR_READONLY) {
                flagsStr[0] = 'R';
            }
            if (flags & FATX_FILEATTR_HIDDEN) {
                flagsStr[1] = 'H';
            }
            if (flags & FATX_FILEATTR_SYSTEM) {
                flagsStr[2] = 'S';
            }
            if (flags & FATX_FILEATTR_ARCHIVE) {
                flagsStr[3] = 'A';
            }

            // check we don't have any unknown flags
            /*
                        if (flags & 0xc8) {
                            VIDEO_ATTR=0xffe8e8e8;
                            printk("WARNING: file %s has unknown flags %x\n", filename, flags);
                        }
            */

            VIDEO_ATTR = 0xffe8e8e8;
            printk("/%s  [%s] (SZ:%i CL%x))\n", filename, flagsStr,
                   fileSize, entryClusterId);

            // If it is a sub-directory, recurse
            /*
            if (flags & FATX_FILEATTR_DIRECTORY) {
                _DumpFATXTree(partition, entryClusterId, nesting+1);
            }
            */
            // have we hit the end of the directory yet?
        }

        if (endOfDirectory) {
            break;
        }
        clusterId = getNextClusterInChain(partition, clusterId);
    }
}

bool FATXLoadFromDisk(FATXPartition *partition, FATXFILEINFO *fileinfo) {
    unsigned char  clusterData[partition->clusterSize];
    int            fileSize = fileinfo->fileSize;
    int            written;
    int            clusterId = fileinfo->clusterId;
    unsigned char *ptr;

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
        // free(fileinfo->buffer);
        // fileinfo->buffer = NULL;
        return false;
    }
    return true;
}

int FATXFindFile(FATXPartition *partition, char *filename, int clusterId, FATXFILEINFO *fileinfo) {
    int i = 0;
#ifdef FATX_DEBUG
    VIDEO_ATTR = 0xffc8c8c8;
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

int _FATXFindFile(FATXPartition *partition, char *filename, int clusterId, FATXFILEINFO *fileinfo) {
    unsigned char *curEntry;
    unsigned char  clusterData[partition->clusterSize];
    int            i = 0;
    int            endOfDirectory;
    uint32_t       filenameSize;
    uint32_t       flags;
    uint32_t       entryClusterId;
    uint32_t       fileSize;
    char           seekFilename[50];
    char           foundFilename[50];
    char          *slashPos;
    int            lookForDirectory = 0;
    int            lookForFile      = 0;

    // work out the filename we're looking for
    slashPos                        = strrchr0(filename, '/');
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
    VIDEO_ATTR = 0xffc8c8c8;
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
            entryClusterId              = *((uint32_t *)(curEntry + 0x2c));
            fileSize                    = *((uint32_t *)(curEntry + 0x30));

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
static bool readRawChainMapEntry(FATXPartition *partition, const uint32_t clusterId, uint32_t *entry) {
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
        *entry = *(uint16_t *)&partition->chainMapCache[offset % 512];
    } else {
        *entry = *(uint32_t *)&partition->chainMapCache[offset % 512];
    }

    return true;
}

// Read the chain map entry of a cluster. next is -1 at the end of the chain, or if the entry isn't valid.
static bool readChainMapEntry(FATXPartition *partition, const uint32_t clusterId, int *next) {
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

uint32_t getNextClusterInChain(FATXPartition *partition, const int clusterId) {
    int nextClusterId;

    if (readChainMapEntry(partition, clusterId, &nextClusterId) == false) {
        VIDEO_ATTR = 0xffe8e8e8;
        printk("getNextClusterInChain : Unable to read chain map entry of cluster %i\n", clusterId);
    }

    return nextClusterId;
}

bool LoadFATXCluster(const FATXPartition *partition, const int clusterId, unsigned char *clusterData) {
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


int FATXRawRead(const unsigned char driveId, uint64_t sector, uint64_t byte_offset, int byte_len, unsigned char *buf) {
    int byte_read = 0;

    // printk("rawread: sector=0x%X, byte_offset=0x%X, len=%d\n", sector, byte_offset, byte_len);

    sector += byte_offset / 512;
    byte_offset %= 512;

    while (byte_len) {
        int nThisTime = 512;

        if (byte_len < 512) {
            nThisTime = byte_len;
        }

        if (byte_offset) {
            // unsigned char ba[512];
            if (BootIdeReadSector(driveId, buf, sector, 0, 512)) {
                VIDEO_ATTR = 0xffe8e8e8;
                printk("Unable to get first sector\n");
                return false;
            }
            // memcpy(buf, &ba[byte_offset], nThisTime-byte_offset);
            buf += nThisTime - byte_offset;
            byte_len -= nThisTime - byte_offset;
            byte_read += nThisTime - byte_offset;
            byte_offset = 0;
        } else {
            if (BootIdeReadSector(driveId, buf, sector, 0, nThisTime)) {
                VIDEO_ATTR = 0xffe8e8e8;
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

void CloseFATXPartition(FATXPartition *partition) {
    if (partition != NULL) {
        free(partition);
        partition = NULL;
    }
}

void FATXCreateDirectoryEntry(unsigned char *buffer, char *entryName, unsigned int entryNumber, unsigned int cluster) {
    unsigned int offset   = entryNumber * 0x40;

    FATXDIRINFO *dirEntry = (FATXDIRINFO *)&buffer[offset];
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
static uint32_t lastUsableCluster(const FATXPartition *partition) {
    if (partition->partitionSize <= partition->cluster1Address) {
        return 0;
    }
    return (partition->partitionSize - partition->cluster1Address) / partition->clusterSize;
}

static uint64_t clusterOffset(const FATXPartition *partition, const uint32_t clusterId) {
    return partition->cluster1Address + (uint64_t)(clusterId - 1) * partition->clusterSize;
}

// Write one sector. offset is in bytes from the start of the partition, and a multiple of 512.
static bool writePartitionSector(const FATXPartition *partition, const uint64_t offset, const unsigned char *data) {
    if (offset + 512 > partition->partitionSize) {
        return false;
    }
    return BootIdeWriteSector(partition->nDriveIndex, data, partition->partitionStart + offset / 512, DEFAULT_WRITE_RETRY) == 0;
}

static bool flushPartition(const FATXPartition *partition) {
    return BootIdeFlushCache(partition->nDriveIndex) == 0;
}

static bool writeChainMapEntry(FATXPartition *partition, const uint32_t clusterId, const uint32_t entry) {
    const uint32_t offset = clusterId * partition->chainMapEntrySize;
    uint32_t       oldEntry;

    // Also loads the sector in the cache.
    if (readRawChainMapEntry(partition, clusterId, &oldEntry) == false) {
        return false;
    }

    if (partition->chainMapEntrySize == 2) {
        *(uint16_t *)&partition->chainMapCache[offset % 512] = entry;
    } else {
        *(uint32_t *)&partition->chainMapCache[offset % 512] = entry;
    }

    if (writePartitionSector(partition, FATX_PARTITION_HEADERSIZE + (uint64_t)(offset / 512) * 512, partition->chainMapCache) == false) {
        partition->chainMapSector = FATX_NO_CHAINMAP_SECTOR; // No idea what's on the disk now.
        return false;
    }
    return true;
}

// Find a free cluster after the given one. Returns 0 if there is none.
static uint32_t findFreeCluster(FATXPartition *partition, const uint32_t after) {
    const uint32_t last = lastUsableCluster(partition);
    uint32_t       entry;

    for (uint32_t clusterId = after + 1; clusterId <= last; clusterId++) {
        if (readRawChainMapEntry(partition, clusterId, &entry) == false) {
            return 0;
        }
        if (entry == FATX_CHAINMAP_FREE) {
            return clusterId;
        }
    }
    return 0;
}

static void freeClusterChain(FATXPartition *partition, const uint32_t firstCluster) {
    int clusterId = firstCluster;
    int next;

    // The entry is free once it was visited, so a chain that loops ends too.
    while (clusterId != -1 && readChainMapEntry(partition, clusterId, &next) && writeChainMapEntry(partition, clusterId, FATX_CHAINMAP_FREE)) {
        clusterId = next;
    }
}

// Write one folder entry. It never crosses a sector, so it's written whole or not at all.
static bool writeFolderEntry(const FATXPartition *partition, const uint64_t offset, const void *entry) {
    unsigned char sector[512];

    if (FATXRawRead(partition->nDriveIndex, partition->partitionStart, offset - offset % 512, 512, sector) != 512) {
        return false;
    }
    memcpy(&sector[offset % 512], entry, FATX_DIRECTORYENTRY_SIZE);
    return writePartitionSector(partition, offset - offset % 512, sector) && flushPartition(partition);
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
static bool searchFolder(FATXPartition *partition, const int folderCluster, const char *name, FolderSearch *search) {
    unsigned char sector[512];
    uint32_t      mapEntry;
    int           clusterId = folderCluster;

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
            const FATXDIRINFO *info   = (const FATXDIRINFO *)&sector[i % 512];

            if (i % 512 == 0 && FATXRawRead(partition->nDriveIndex, partition->partitionStart, offset, 512, sector) != 512) {
                return false;
            }

            if (checkForLastDirectoryEntry((const unsigned char *)info)) {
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
static uint32_t makeFolderCluster(FATXPartition *partition) {
    const uint32_t clusterId = findFreeCluster(partition, 0);
    unsigned char  sector[512];

    if (clusterId == 0) {
        return 0;
    }

    memset(sector, 0xff, sizeof(sector));
    for (uint32_t i = 0; i < partition->clusterSize; i += 512) {
        if (writePartitionSector(partition, clusterOffset(partition, clusterId) + i, sector) == false) {
            return 0;
        }
    }
    if (flushPartition(partition) && writeChainMapEntry(partition, clusterId, FATX_CHAINMAP_END) && flushPartition(partition)) {
        return clusterId;
    }
    return 0;
}

static bool addFolderEntry(FATXPartition *partition, const FolderSearch *search, const void *entry) {
    unsigned char endEntry[FATX_DIRECTORYENTRY_SIZE];
    uint64_t      offset     = search->freeOffset;
    uint32_t      newCluster = 0;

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

static bool canWriteName(const FATXPartition *partition, const char *name) {
    const int length = strlen(name);

    // The Xbox kernel uses 4 byte chain map entries from 0xfff0 entries, OpenFATXPartition a bit later. Don't write in between.
    if (partition->chainMapEntrySize == 2 && partition->clusterCount + 1 >= 0xfff0) {
        return false;
    }
    return length >= 1 && length <= FATX_FILENAME_MAX;
}

// Create a folder. Returns its first cluster, also if it already exists, or -1 if it fails.
int FATXMakeDir(FATXPartition *partition, int parentCluster, char *name) {
    unsigned char entry[FATX_DIRECTORYENTRY_SIZE];
    FolderSearch  search;
    uint32_t      clusterId;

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
static uint32_t writeFileData(FATXPartition *partition, const unsigned char *data, const uint32_t size) {
    const uint32_t clusterCount = (size - 1) / partition->clusterSize + 1;
    unsigned char  sector[512];
    uint32_t       firstCluster = 0;
    uint32_t       clusterId    = 0;
    uint32_t       written      = 0;

    // Data first. The clusters are still free, so nothing is lost if it stops here.
    for (uint32_t i = 0; i < clusterCount; i++) {
        clusterId = findFreeCluster(partition, clusterId);
        if (clusterId == 0) {
            return 0; // Disk is full
        }
        if (i == 0) {
            firstCluster = clusterId;
        }
        for (uint32_t offset = 0; offset < partition->clusterSize; offset += 512) {
            const uint32_t length = (size - written < 512) ? size - written : 512;

            memset(sector, 0, sizeof(sector));
            memcpy(sector, &data[written], length);
            written += length;
            if (writePartitionSector(partition, clusterOffset(partition, clusterId) + offset, sector) == false) {
                return 0;
            }
        }
    }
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
bool FATXWriteFile(FATXPartition *partition, int folderCluster, char *name, const unsigned char *data, uint32_t size) {
    unsigned char entry[FATX_DIRECTORYENTRY_SIZE];
    FATXDIRINFO  *info = (FATXDIRINFO *)entry;
    FolderSearch  search;
    uint32_t      firstCluster;
    bool          result;

    if (partition == NULL || size == 0 || canWriteName(partition, name) == false || searchFolder(partition, folderCluster, name, &search) == false) {
        return false;
    }
    if (search.found && (search.entry.Attrib & FATX_FILEATTR_DIRECTORY)) {
        return false;
    }

    firstCluster = writeFileData(partition, data, size);
    if (firstCluster == 0) {
        return false;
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

void FATXSetBRFR(const unsigned char driveId) {
    unsigned char buffer[512];
    unsigned int  counter;

    memset(buffer, 0, 512);
    for (counter = 1; counter < 1024; counter++) {                               // Set first 512KB of HDD to 0x00.
        if (BootIdeWriteSector(driveId, buffer, counter, DEFAULT_WRITE_RETRY)) { // 512KB = 1024 sectors.
            printk("\n           FATXSetBRFR: Write error, sector %u   ", counter);
            cromwellWarning();
            return;
        }
    }

    sprintf((char *)buffer, "BRFR");

    // Write "BRFR" string and number of boots(0) at absolute offset 0x600
    if (BootIdeWriteSector(driveId, buffer, 3, DEFAULT_WRITE_RETRY)) {
        printk("\n           FATXSetBRFR: Write error, sector %u   ", 3);
        cromwellWarning();
        return;
    }

    tsaHarddiskInfo[driveId].m_enumDriveType = EDT_XBOXFS;
}

bool FATXCheckMBR(const unsigned char driveId) {
    unsigned char ba[512];

    if (BootIdeReadSector(driveId, &ba[0], 0x00, 0, 512)) {
        printk("\n\n\n           FATXCheckMBR : Unable to read MBR sector\n");
        return 0;
    } else {
        // Check magic
        for (unsigned char i = 0; i < LBA48_Partition_Table_Magic_Size; i++) {
            if (ba[i] != LBA48_Partition_Table_Magic[i]) {
                return 0;
            }
        }
    }
    return 1;
}

bool FATXCheckFATXMagic(const unsigned char driveId) {
    unsigned char ba[512];
    if (BootIdeReadSector(driveId, &ba[0], 0x03, 0, 512)) {
        printk("\n\n\n           FATXCheckFATXMagic : Unable to read MBR sector\n");
        return false;
    }

    if ((ba[0] == 'B') && (ba[1] == 'R') && (ba[2] == 'F') && (ba[3] == 'R')) {
        tsaHarddiskInfo[driveId].m_enumDriveType = EDT_XBOXFS;
    }

    return true;
}

void FATXSetMBR(const unsigned char driveId, const XboxPartitionTable *p_table) {
    const unsigned char *sourceTable = (const unsigned char *)p_table;
    // Write on sector 0
    if (BootIdeWriteSector(driveId, sourceTable, 0, DEFAULT_WRITE_RETRY)) {
        printk("\n           FATXSetMBR: Write error, sector %u   ", 0);
        cromwellWarning();
        return;
    }

    // TODO: Write on last sector
    tsaHarddiskInfo[driveId].m_fHasPartitionTable = 1;
}

void FATXSetInitMBR(const unsigned char driveId) {
    FATXSetMBR(driveId, &BackupPartTbl);
}

void FATXFormatCacheDrives(const unsigned char driveId, const bool verbose) {
    unsigned char    buffer[512], headerBuf[0x1000], driveLetter[3];
    unsigned char   *ptrBuffer;
    unsigned int     counter;
    unsigned int     whichpartition;
    PARTITIONHEADER *header;

    VIDEO_ATTR = 0xffd8d8d8;

    if (tsaHarddiskInfo[driveId].m_enumDriveType != EDT_XBOXFS) {
        FATXSetBRFR(driveId);
    }

    memset(headerBuf, 0xff, 0x1000); // First sector(and only one used) of the Partition header area.
    header              = (PARTITIONHEADER *)headerBuf;
    header->magic       = FATX_PARTITION_MAGIC; // Whooo, magic!
    header->volumeID    = 'X';                  // Goes with the HDD.
    header->clusterSize = 0x20;                 // 16KB cluster, so 32 clusters per sector.
    header->nbFAT       = 1;                    // Always 1.
    header->unknown     = 0;                    // Always 0.
    memset(header->unused, 0xff, 4078);         // Fill unused area with 0xff.
    // Partition header is ready. It's the same for all "stock" partitions.
    // It's not necessary to fill unused area up to 0x1000 because we'll only write the first 512 bytes of headerBuf
    // onto the HDD. Let's do it for the exercise OK? A few wasted cycles isn't going to hurt anybody.

    ptrBuffer = (unsigned char *)malloc(192 * 512); // chainmap buffer total length.
    memset(ptrBuffer, 0x0, 512 * 192);
    ptrBuffer[0] = 0xf8; // First 2 clusters are 0xFFF8 in word mode (FATX16).
    ptrBuffer[1] = 0xff;
    ptrBuffer[2] = 0xff;
    ptrBuffer[3] = 0xff;

    // Cycle through all 3 cache partitions.
    for (whichpartition = SECTOR_CACHE1; whichpartition <= SECTOR_CACHE3; whichpartition += (SECTOR_CACHE2 - SECTOR_CACHE1)) {
        if (whichpartition == SECTOR_CACHE1) {
            sprintf((char *)driveLetter, "%s", "X:");
            header->volumeID = 'X';
        } else if (whichpartition == SECTOR_CACHE2) {
            sprintf((char *)driveLetter, "%s", "Y:");
            header->volumeID = 'Y';
        } else {
            sprintf((char *)driveLetter, "%s", "Z:");
            header->volumeID = 'Z';
        }

        memset(buffer, 0xff, 512); // Killer buffer.

        if (verbose) {
            printk("\n\n           %s  Writing Boot Block.   ", driveLetter);
        }
        // Starting (from 0 to 512*8 = 0x1000). Erasing Partition header data.
        // 4KB so 8*512 bytes sectors.
        for (counter = whichpartition; counter < (whichpartition + 8); counter++) {
            if (BootIdeWriteSector(driveId, buffer, counter, DEFAULT_WRITE_RETRY)) {
                printk("\n           Write error, sector %u   ", counter);
                cromwellWarning();
                return;
            }
        }
        // Write Partition info on first sector. Last seven sectors of the first 0x1000 are already 0xff anyway.
        if (BootIdeWriteSector(driveId, headerBuf, whichpartition, DEFAULT_WRITE_RETRY)) { // Partition header write.
            printk("\n           Write error, sector %u   ", whichpartition);
            cromwellWarning();
            return;
        }
        if (verbose)
            cromwellSuccess();

        if (verbose)
            printk("           %s  Writing Cluster Chain map.   ", driveLetter);
        if (BootIdeWriteMultiple(driveId, ptrBuffer, whichpartition + 8, 192, DEFAULT_WRITE_RETRY)) { // Initial Cluster chain map write.
            printk("\n           Write error, Cluster Chainmap   ");                                  // Length for cache drive is fixed at 192 sectors
            cromwellWarning();
            return;
        }
        if (verbose)
            cromwellSuccess();

        if (verbose)
            printk("           %s  Finalizing.   ", driveLetter);
        // Root Dir (from 512*200 = 0x19000 to 0x1d000 = 512*232)
        memset(buffer, 0x00, 512);
        // Format 2 first clusters
        for (counter = (whichpartition + 200); counter < (whichpartition + 200 + (32 * 2)); counter++) {
            if (BootIdeWriteSector(driveId, buffer, counter, DEFAULT_WRITE_RETRY)) {
                printk("\n           Write error, sector %u   ", counter);
                cromwellWarning();
                return;
            }
        }
        // For a total of 264 sectors written, each partition.
        if (verbose) {
            cromwellSuccess();
        }
    }
    free(ptrBuffer);
}

void FATXFormatDriveC(const unsigned char driveId, const bool verbose) {
    unsigned char    buffer[512], headerBuf[0x1000];
    unsigned char   *ptrBuffer;


    unsigned int     counter;
    PARTITIONHEADER *header;

    if (tsaHarddiskInfo[driveId].m_enumDriveType != EDT_XBOXFS) {
        FATXSetBRFR(driveId);
    }

    memset(headerBuf, 0xff, 0x1000); // First sector(and only one used) of the Partition header area.
    header              = (PARTITIONHEADER *)headerBuf;
    header->magic       = FATX_PARTITION_MAGIC; // Whooo, magic!
    header->volumeID    = 'C';                  // Goes with the HDD.
    header->clusterSize = 0x20;                 // 16KB cluster, so 32 clusters per sector.
    header->nbFAT       = 1;                    // Always 1.
    header->unknown     = 0;                    // Always 0.
    memset(header->unused, 0xff, 4078);         // Fill unused area with 0xff.
    // Partition header is ready. It's the same for all "stock" partitions.
    // It's not necessary to fill unused area up to 0x1000 because we'll only write the first 512 bytes of headerBuf
    // onto the HDD. Let's do it for the exercise OK? A few wasted cycles isn't going to hurt anybody.

    ptrBuffer = (unsigned char *)malloc(128 * 512); // chainmap buffer total length.
    memset(ptrBuffer, 0x0, 512 * 128);

    ptrBuffer[0] = 0xf8; // First 2 clusters are 0xFFF8  and 0xFFFF in word mode cluster.
    ptrBuffer[1] = 0xff;
    ptrBuffer[2] = 0xff;
    ptrBuffer[3] = 0xff;

    memset(buffer, 0xff, 512); // Killer buffer.

    if (verbose)
        printk("\n\n           Writing Boot Block.   ");
    // Starting (from 0 to 512*8 = 0x1000). Erasing Partition header data.
    // 4KB so 8*512 bytes sectors.
    for (counter = SECTOR_SYSTEM; counter < (SECTOR_SYSTEM + 8); counter++) {
        if (BootIdeWriteSector(driveId, buffer, counter, DEFAULT_WRITE_RETRY)) {
            printk("\n           Write error, sector %u   ", counter);
            cromwellWarning();
            return;
        }
    }
    // Write Partition info on first sector. lest seven sectors of the first 0x1000 are already 0xff anyway.
    if (BootIdeWriteSector(driveId, headerBuf, SECTOR_SYSTEM, DEFAULT_WRITE_RETRY)) { // Partition header write.
        printk("\n           Write error, sector %u   ", SECTOR_SYSTEM);
        cromwellWarning();
        return;
    }
    if (verbose)
        cromwellSuccess();

    if (verbose)
        printk("\n\n           Writing Cluster Chain map.   ");


    if (BootIdeWriteMultiple(driveId, ptrBuffer, SECTOR_SYSTEM + 8, 128, DEFAULT_WRITE_RETRY)) { // Initial Cluster chain map write.
        printk("\n           Write error, Cluster Chainmap   ");                                 // Length for C: drive is fixed at 128 sectors
        cromwellWarning();
        return;
    }
    free(ptrBuffer);


    if (verbose) {
        cromwellSuccess();
    }

    if (verbose) {
        printk("\n\n           Finalizing.   ");
    }

    // Root Dir (from 512*136 = 0x11000 )
    memset(buffer, 0x00, 512);
    // Format 2 first clusters
    for (counter = (SECTOR_SYSTEM + 136); counter < (SECTOR_SYSTEM + 136 + (32 * 2)); counter++) {
        if (BootIdeWriteSector(driveId, buffer, counter, DEFAULT_WRITE_RETRY)) {
            printk("\n           Write error, sector %u   ", counter);
            cromwellWarning();
            return;
        }
    }
    // For a total of 200 consecutive sectors written.
    if (verbose) {
        cromwellSuccess();
    }
}

void FATXFormatDriveE(const unsigned char driveId, const bool verbose) {
    unsigned char    buffer[512], headerBuf[0x1000], i;
    unsigned char   *ptrBuffer;
    unsigned int     counter;
    PARTITIONHEADER *header;

    if (tsaHarddiskInfo[driveId].m_enumDriveType != EDT_XBOXFS) {
        FATXSetBRFR(driveId);
    }

    memset(headerBuf, 0xff, 0x1000); // First sector(and only one used) of the Partition header area.
    header              = (PARTITIONHEADER *)headerBuf;
    header->magic       = FATX_PARTITION_MAGIC; // Whooo, magic!
    header->volumeID    = 'E';                  // Goes with the HDD.
    header->clusterSize = 0x20;                 // 16KB cluster, so 32 clusters per sector.
    header->nbFAT       = 1;                    // Always 1.
    header->unknown     = 0;                    // Always 0.
    memset(header->unused, 0xff, 4078);         // Fill unused area with 0xff.
    // Partition header is ready. It's the same for all "stock" paritions.
    // It's not necessary to fill unused area up to 0x1000 because we'll only write the first 512 bytes of headerBuf
    // onto the HDD. Let's do it for the exercise OK? A few wasted cycles isn't going to hurt anybody.

    ptrBuffer = (unsigned char *)malloc(256 * 512); // chainmap buffer. Length is of a single MULTIPLE WRITE ATA command.
    memset(ptrBuffer, 0x0, 512 * 256);

    memset(buffer, 0xff, 512); // Killer buffer.

    if (verbose)
        printk("\n\n           Writing Boot Block.   ");
    // Starting (from 0 to 512*8 = 0x1000). Erasing Partition header data.
    // 4KB so 8*512 bytes sectors.
    for (counter = SECTOR_STORE; counter < (SECTOR_STORE + 8); counter++) {
        if (BootIdeWriteSector(driveId, buffer, counter, DEFAULT_WRITE_RETRY)) {
            printk("\n           Write error, sector %u   ", counter);
            cromwellWarning();
            return;
        }
    }
    // Write Partition info on first sector. last seven sectors of the first 0x1000 are already 0xff anyway.
    if (BootIdeWriteSector(driveId, headerBuf, SECTOR_STORE, DEFAULT_WRITE_RETRY)) { // Partition header write.
        printk("\n           Write error, sector %u   ", SECTOR_STORE);
        cromwellWarning();
    }
    if (verbose)
        cromwellSuccess();

    if (verbose)
        printk("\n\n           Writing Cluster Chain map.   ");

    for (i = 0; i < 9; i++) { // Must be done 9 times as WRITE MULTIPLE will only take buffers of 256 sectors long.
        // Start by writing 0 everywhere, skip the first 144 sectors to write 9*256 sectors up to the end,
        // Reuse 9 times memory allocated (all set to 0x00) of 256*512 bytes in size
        if (BootIdeWriteMultiple(driveId, ptrBuffer, SECTOR_STORE + 8 + 144 + (i << 8), 256, DEFAULT_WRITE_RETRY)) { // Initial Cluster chain map write.
            printk("\n           Write error, Cluster Chainmap   ");                                                 // Length for E: drive is fixed at 2448 sectors
            cromwellWarning();
            return;
        }
    }
    memset(ptrBuffer, 0xff, 4 * 7); // We'll use 5 clusters for base folders(+2 first clusters used as specs).
    ptrBuffer[0] = 0xf8;            // First cluster is 0xFFFFFFF8 in 4 byte mode cluster.

    // One last time for the first 144 sectors, with initial cluster entries.
    if (BootIdeWriteMultiple(driveId, ptrBuffer, SECTOR_STORE + 8, 144, DEFAULT_WRITE_RETRY)) { // Initial Cluster chain map write.
        printk("\n           Write error, Cluster Chainmap   ");                                // Length for E: drive is fixed at 2448 sectors
        cromwellWarning();
        return;
    }
    free(ptrBuffer);

    if (verbose)
        cromwellSuccess();

    if (verbose)
        printk("\n\n           Finalizing, creating directories.   ");
    // Root Dir (from 512*2456 = 0x133000 to 0x1d000 = 512*232)
    // memset(buffer,0xff,512);
    // Format 6 first clusters
    ptrBuffer = (unsigned char *)malloc(224 * 512); // chainmap buffer. Length is of a single MULTIPLE WRITE ATA command.
    memset(ptrBuffer, 0x00, 512 * 224);

    if (BootIdeWriteMultiple(driveId, ptrBuffer, SECTOR_STORE + 2456, 224, DEFAULT_WRITE_RETRY)) { // Format 7 first clusters.
        printk("\n           Write error, Clusters 0 to 6   ");                                    // Length is fixed at 224 sectors
        cromwellWarning();
        return;
    }
    free(ptrBuffer);

    // memset(buffer,0x00,512);
    // TDATA Dir points to Cluster 2
    FATXCreateDirectoryEntry(buffer, "TDATA", 0, 2);
    // UDATA Dir points to Cluster 4
    FATXCreateDirectoryEntry(buffer, "UDATA", 1, 4);
    // CACHE Dir points to Cluster 6
    FATXCreateDirectoryEntry(buffer, "CACHE", 2, 6);
    if (BootIdeWriteSector(driveId, buffer, SECTOR_STORE + 2456, DEFAULT_WRITE_RETRY)) { // Write Cluster 1(E: Root).
        printk("\n           Write error, sector %u   ", SECTOR_STORE + 2456);
        cromwellWarning();
        return;
    }

    memset(buffer, 0x00, 512);
    // CACHE dir is empty to 0x00 everywhere.
    // BootIdeWriteSector(nIndexDrive,buffer,SECTOR_STORE+2456+32+32+32+32+32+32);   // Write Cluster 6(CACHE).
    //  FFFE0000 Dir points to Cluster 3
    FATXCreateDirectoryEntry(buffer, "FFFE0000", 0, 3);
    if (BootIdeWriteSector(driveId, buffer, SECTOR_STORE + 2456 + 32, DEFAULT_WRITE_RETRY)) { // Write Cluster 2(TDATA).
        printk("\n           Write error, sector %u   ", SECTOR_STORE + 2456 + 32);
        cromwellWarning();
        return;
    }
    memset(buffer, 0x00, 512);
    // Music Dir points to Cluster 5
    FATXCreateDirectoryEntry(buffer, "Music", 0, 5);
    if (BootIdeWriteSector(driveId, buffer, SECTOR_STORE + 2456 + 32 + 32 + 32, DEFAULT_WRITE_RETRY)) { // Write Cluster 4(UDATA).
        printk("\n           Write error, sector %u   ", SECTOR_STORE + 2456 + 32 + 32 + 32);
        cromwellWarning();
        return;
    }
    // For a total of 2648 sectors written
    if (verbose) {
        cromwellSuccess();
    }
}

void FATXFormatExtendedDrive(const unsigned char driveId, const unsigned char partition, const uint64_t lbaStart, const uint64_t lbaSize) {
    if (partition >= XboxPartitionTableEntryCount) {
        VIDEO_ATTR = 0xffff0000;
        printk("\n\1                Partition index out of bounds");
        cromwellWarning();
        return;
    }

    unsigned char    buffer[512], headerBuf[0x1000];
    unsigned int     i;
    unsigned char   *ptrBuffer;
    uint64_t         counter;
    uint32_t         chainmapSize = 0, firstWriteSize;
    PARTITIONHEADER *header;

    VIDEO_ATTR              = 0xffd8d8d8;

    XboxPartitionTable *mbr = (XboxPartitionTable *)buffer;

    if (tsaHarddiskInfo[driveId].m_enumDriveType != EDT_XBOXFS) {
        FATXSetBRFR(driveId);
    }

    // CalculateClusterSize() returns KB, everything here is in 512-byte sectors.
    const unsigned int clusterSize = CalculateClusterSize(lbaSize) * 2;

    // Calculate size of FAT, in number of 512-byte sectors.
    chainmapSize                   = (lbaSize / clusterSize);                            // Divide total of sectors(512 bytes) by number of sector contained in a cluster
    chainmapSize                   = chainmapSize * ((lbaSize < FATX16_MAXLBA) ? 2 : 4); // Multiply by length(in bytes) of a single entry in FAT.
                                                                                         // FATX16 has 2 byte FAT entries and FATX32 has 4 bytes entries.
    chainmapSize                   = (chainmapSize >> 9);                                // Divide by 512bytes,

    // Round it to 4096 byte boundary
    while ((chainmapSize % 8) != 0) {
        chainmapSize += 1;
    }

    if (tsaHarddiskInfo[driveId].m_fHasPartitionTable == 1) {
        if (BootIdeReadSector(driveId, &buffer[0], 0x00, 0, 512)) {
            VIDEO_ATTR = 0xffff0000;
            printk("\n\1                Unable to read Partition Table sector");
            cromwellWarning();
            return;
        }
    } else {
        // If no MBR already on disk
        memcpy(mbr, &BackupPartTbl, sizeof(BackupPartTbl)); // Copy backup in working buffer and work from there.
    }

    printk("\n\n\n           Writing partition table in MBR.   ");
    mbr->TableEntries[partition].Flags    = PE_PARTFLAGS_IN_USE;
    mbr->TableEntries[partition].LBAStart = (uint32_t)(lbaStart & LBA_LOWER_BITS);
    ;
    mbr->TableEntries[partition].LBAStart_high = (uint16_t)((lbaStart >> 32) & LBA_HIGHER_BITS);
    mbr->TableEntries[partition].LBASize       = (uint32_t)(lbaSize & LBA_LOWER_BITS);
    mbr->TableEntries[partition].LBASize_high  = (uint16_t)((lbaSize >> 32) & LBA_HIGHER_BITS);
    FATXSetMBR(driveId, mbr);
    cromwellSuccess();

    memset(headerBuf, 0xff, 0x1000); // First sector(and only one used) of the Partition header area.
    header              = (PARTITIONHEADER *)headerBuf;
    header->magic       = FATX_PARTITION_MAGIC;       // Whoop, magic!
    header->volumeID    = partition <= 5 ? 'F' : 'G'; // Goes with the HDD.
    header->clusterSize = clusterSize;                // 16KB = 32 sector/cluster. 32KB = 64 sector/cluster. 64KB = 128 sector/cluster.
    header->nbFAT       = 1;                          // Always 1.
    header->unknown     = 0;                          // Always 0.
    memset(header->unused, 0xff, 4078);               // Fill unused area with 0xff.
    // Partition header is ready.
    // It's not necessary to fill unused area up to 0x1000 because we'll only write the first 512 bytes of headerBuf
    // onto the HDD. Let's do it for the exercise OK? A few wasted cycles isn't going to hurt anybody.

    ptrBuffer = (unsigned char *)malloc(256 * 512); // chainmap buffer. Length is of a single MULTIPLE WRITE ATA command.
    memset(ptrBuffer, 0x0, 512 * 256);

    // The first write holds the initial cluster entries. It takes what remains so all the others are 256 sectors long.
    firstWriteSize = chainmapSize % 256;
    if (firstWriteSize == 0 && chainmapSize != 0) {
        firstWriteSize = 256;
    }

    memset(buffer, 0xff, 512); // Killer buffer.

    printk("\n\n           Writing Boot Block.   ");
    // Starting (from 0 to 512*8 = 0x1000). Erasing Partition header data.
    // 4KB so 8*512 bytes sectors.
    for (counter = lbaStart; counter < (lbaStart + 8); counter++) {
        if (BootIdeWriteSector(driveId, buffer, counter, DEFAULT_WRITE_RETRY)) {
            printk("\n           Write error, sector %u   ", (uint32_t)counter);
            cromwellWarning();
            return;
        }
    }

    // Write Partition info on first sector. last seven sectors of the first 0x1000 are already 0xff anyway.
    if (BootIdeWriteSector(driveId, headerBuf, lbaStart, DEFAULT_WRITE_RETRY)) { // Partition header write.
        printk("\n           Write error, sector %u   ", (uint32_t)lbaStart);
        cromwellWarning();
        return;
    }

    cromwellSuccess();

    printk("\n\n           Writing Cluster Chain map.   ");


    for (i = 0; i < ((chainmapSize - firstWriteSize) >> 8); i++) { // Must be done multiple times as WRITE MULTIPLE will only take buffers of 256 sectors long.
                                                                   // In fact, the number of time chainmapSize can fit 256.
        // Start by writing 0 everywhere, skip the first 144 sectors to write 9*256 sectors up to the end,
        // Reuse n times memory allocated (all set to 0x00) of 256*512 bytes in size in the event (chainmapSize % 256) != 0.
        if (BootIdeWriteMultiple(driveId, ptrBuffer, lbaStart + 8 + firstWriteSize + (i << 8), 256, DEFAULT_WRITE_RETRY)) { // Initial Cluster chain map write.
            printk("\n           Write error, Cluster Chainmap   ");                                                        // Length for E: drive is fixed at 2448 sectors
            cromwellWarning();
            return;
        }
    }

    if (firstWriteSize) {
        if (lbaSize >= FATX16_MAXLBA) {
            memset(ptrBuffer, 0xff, 4 * 2); // FATX32 partition, cluster entry is Dword-sized
        } else {
            memset(ptrBuffer, 0xff, 2 * 2);
        }
        ptrBuffer[0] = 0xf8; // FATX16 partitions, cluster entry is word-sized

        // One last time for the first 144 sectors, with initial cluster entries.
        if (BootIdeWriteMultiple(driveId, ptrBuffer, lbaStart + 8, firstWriteSize, DEFAULT_WRITE_RETRY)) { // Initial Cluster chain map write.
            printk("\n           Write error, Cluster Chainmap   ");                                       // Length for E: drive is fixed at 2448 sectors
            cromwellWarning();
            return;
        }
    }
    free(ptrBuffer);
    cromwellSuccess();

    // Root Dir
    // 2 clusters formatted.
    printk("\n\n           Finalizing.   ");

    ptrBuffer = (unsigned char *)malloc(clusterSize * 2 * 512); // 2 first clusters.
    memset(ptrBuffer, 0xff, 512 * clusterSize * 2);

    // Up to 256 sectors per command, that's less than 2 clusters on huge partitions.
    for (i = 0; i < clusterSize * 2; i += 256) {
        const unsigned int remaining = clusterSize * 2 - i;

        if (BootIdeWriteMultiple(driveId, ptrBuffer + i * 512, lbaStart + 8 + chainmapSize + i, remaining < 256 ? remaining : 256, DEFAULT_WRITE_RETRY)) {
            printk("\n           Write error, Clusters 0 to 1   ");
            cromwellWarning();
            return;
        }
    }

    free(ptrBuffer);
    // for a total of 8 + chainmapSize + (clustersize * 2) sectors written.
    cromwellSuccess();


    return;
}
