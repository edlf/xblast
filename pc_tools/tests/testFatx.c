// SPDX-License-Identifier: GPL-2.0-or-later

#include "BootFATX.h"
#include "BootIde.h"
#include "HDDFormatMenuActions.h"
#include "damage.h"
#include "fakes.h"
#include "host.h"
#include "string.h"
#include "tests.h"
#include "xblast/menu/misc/FileExplorer.h"
#include <stdlib.h>

#define E_START ((uint64_t)SECTOR_STORE * 512)
#define E_SIZE  ((uint64_t)SECTORS_STORE * 512)

static uint8_t  data[200000];
static uint8_t  loaded[200000];

// The checks below read the drive on their own. Reading back with the tested code could hide a mistake made both ways.

static uint32_t clusterSize, clusterCount;
static uint64_t firstCluster;
static uint8_t  used[0x200000 / 8];
static uint32_t usedCount;
static bool     isDamaged;
static bool     hasLongChain;

static uint32_t nextCluster(uint32_t cluster) {
    uint32_t next = 0;

    hostReadDisk(E_START + FATX_PARTITION_HEADERSIZE + (uint64_t)cluster * 4, &next, 4);
    return next;
}

// Returns how many clusters are in the chain
static uint32_t checkChain(uint32_t cluster) {
    uint32_t count = 0;

    while (cluster < 0xFFFFFFF8) {
        if (cluster == 0 || cluster >= clusterCount || (used[cluster / 8] & (1 << (cluster % 8)))) {
            isDamaged = true; // Free, out of the drive or already used
            return count;
        }
        used[cluster / 8] |= 1 << (cluster % 8);
        usedCount++;
        count++;
        cluster = nextCluster(cluster);
    }
    return count;
}

static void checkFolder(uint32_t cluster) {
    checkChain(cluster);
    for (; cluster < 0xFFFFFFF8 && isDamaged == false; cluster = nextCluster(cluster)) {
        for (uint32_t offset = 0; offset < clusterSize; offset += FATX_DIRECTORYENTRY_SIZE) {
            FATXDIRINFO entry;

            hostReadDisk(firstCluster + (uint64_t)(cluster - 1) * clusterSize + offset, &entry, sizeof(entry));
            if (entry.FilenameLength == 0 || entry.FilenameLength == 0xFF) {
                return;
            }
            if (entry.FilenameLength == 0xE5) {
                continue; // Deleted
            }
            if (entry.FilenameLength > FATX_FILENAME_MAX) {
                isDamaged = true;
            } else if (entry.Attrib & FATX_FILEATTR_DIRECTORY) {
                checkFolder(entry.FirstCluster);
            } else if (entry.FileSize != 0) {
                const uint32_t needed = (entry.FileSize + clusterSize - 1) / clusterSize;
                const uint32_t count  = checkChain(entry.FirstCluster);

                if (count < needed) {
                    isDamaged = true;
                } else if (count > needed) {
                    hasLongChain = true;
                }
            }
        }
    }
}

// No damage on E:. Clusters marked as used that aren't part of a file or folder are lost space. A file can also have more
// than it needs.
bool isDriveValid(bool allowLostSpace) {
    static uint32_t chainMap[1024];
    PARTITIONHEADER header;
    uint32_t        marked = 0;

    hostReadDisk(E_START, &header, sizeof(header));
    clusterSize  = header.clusterSize * 512;
    clusterCount = E_SIZE / clusterSize;
    firstCluster = E_START + FATX_PARTITION_HEADERSIZE + ((clusterCount * 4 + 4095) & ~4095);
    usedCount    = 0;
    isDamaged    = header.magic != FATX_PARTITION_MAGIC;
    hasLongChain = false;
    memset(used, 0, sizeof(used));
    if (isDamaged == false) {
        checkFolder(FATX_ROOT_FAT_CLUSTER);
    }

    // The files of these tests are all at the start
    hostReadDisk(E_START + FATX_PARTITION_HEADERSIZE, chainMap, sizeof(chainMap));
    for (int i = 1; i < 1024; i++) {
        marked += chainMap[i] != 0;
    }
    return isDamaged == false && (allowLostSpace ? marked >= usedCount : marked == usedCount && hasLongChain == false);
}

uint64_t countFreeSpace(char letter) {
    static uint8_t chainMap[4 * 1024 * 1024];
    FATXPartition* partition = FATXOpenDrive(0, letter);
    uint64_t       size      = 0;

    if (partition == NULL) {
        return 0;
    }
    hostReadDisk(partition->partitionStart * 512 + FATX_PARTITION_HEADERSIZE, chainMap, partition->cluster1Address - FATX_PARTITION_HEADERSIZE);
    for (uint32_t i = 1; partition->cluster1Address + (uint64_t)i * partition->clusterSize <= partition->partitionSize; i++) {
        const uint8_t* entry = &chainMap[i * partition->chainMapEntrySize];

        size += (entry[0] == 0 && entry[1] == 0 && (partition->chainMapEntrySize == 2 || (entry[2] == 0 && entry[3] == 0))) ? partition->clusterSize : 0;
    }
    CloseFATXPartition(partition);
    return size;
}

static bool writeE(int folder, const char* name, uint32_t size) {
    FATXPartition* partition = FATXOpenDrive(0, 'E');
    const bool     written   = FATXWriteFile(partition, folder, name, data, size);

    CloseFATXPartition(partition);
    return written;
}

static bool isSameE(const char* name, uint32_t size) {
    FATXPartition* partition = FATXOpenDrive(0, 'E');
    FATXFILEINFO   file;
    bool           same = false;

    memset(loaded, 0, sizeof(loaded));
    if (LoadFATXFile(partition, name, &file)) {
        same = file.fileSize == size && memcmp(file.buffer, data, size) == 0;
        free(file.buffer);
    }
    CloseFATXPartition(partition);
    return same;
}

static void fillData(uint8_t seed) {
    for (int i = 0; i < sizeof(data); i++) {
        data[i] = seed + i * 7 + (i >> 8);
    }
}

static void testFormat(void) {
    DirEntry       entries[4];
    FATXPartition* partition;

    startTest("FATX: formatted drives");
    resetXbox(NO_MODCHIP, false);
    CHECK(FATXOpenDrive(0, 'C') == NULL);
    formatDisk();
    partition = FATXOpenDrive(0, 'C');
    CHECK(partition != NULL && FATXReadDir(partition, FATX_ROOT_FAT_CLUSTER, entries, 4) == 0);
    CloseFATXPartition(partition);
    partition = FATXOpenDrive(0, 'E');
    CHECK(partition != NULL && FATXReadDir(partition, FATX_ROOT_FAT_CLUSTER, entries, 4) == 3); // TDATA, UDATA and CACHE
    CloseFATXPartition(partition);
    CHECK(isDriveValid(false));
}

// The root folder is empty and can be written to
static void checkNewPartition(FATXPartition* partition, const char volumeID) {
    static char     name[] = "new.bin";
    PARTITIONHEADER header;
    DirEntry        entries[2];
    FATXFILEINFO    file;

    CHECK(partition != NULL);
    if (partition == NULL) {
        return;
    }
    hostReadDisk(partition->partitionStart * 512, &header, sizeof(header));
    CHECK(header.magic == FATX_PARTITION_MAGIC && header.volumeID == volumeID && header.nbFAT == 1);
    CHECK(FATXReadDir(partition, FATX_ROOT_FAT_CLUSTER, entries, 2) == 0);
    CHECK(FATXWriteFile(partition, FATX_ROOT_FAT_CLUSTER, name, data, 50000));
    CHECK(FATXReadDir(partition, FATX_ROOT_FAT_CLUSTER, entries, 2) == 1);
    if (LoadFATXFile(partition, name, &file)) {
        CHECK(file.fileSize == 50000 && memcmp(file.buffer, data, 50000) == 0);
        free(file.buffer);
    } else {
        CHECK(false);
    }
    CloseFATXPartition(partition);
}

static void testFormatCache(void) {
    startTest("FATX: formatted cache drives");
    resetXbox(NO_MODCHIP, false);
    fillData(3);
    FATXFormatCacheDrives(0, false);
    checkNewPartition(OpenFATXPartition(0, SECTOR_CACHE1, (uint64_t)SECTORS_CACHE1 * 512), 'X');
    checkNewPartition(OpenFATXPartition(0, SECTOR_CACHE2, (uint64_t)SECTORS_CACHE2 * 512), 'Y');
    checkNewPartition(OpenFATXPartition(0, SECTOR_CACHE3, (uint64_t)SECTORS_CACHE3 * 512), 'Z');
}

static void testFreeSpace(void) {
    static const char letters[] = "CEXZ";
    FATXPartition*    partition;
    DirEntry          file;
    uint64_t          size, before;
    FATXNewFile       newFile;
    char              name[20];
    int               calls, result;

    startTest("FATX: free space");
    resetXbox(NO_MODCHIP, false);
    formatDisk();
    FATXFormatCacheDrives(0, false);
    fillData(4);
    for (int i = 0; letters[i] != '\0'; i++) {
        // Files are written and deleted before, while and after it's counted
        partition = FATXOpenDrive(0, letters[i]);
        for (calls = 0; calls < 100000 && (result = FATXGetFreeSpace(partition, 5000, &size)) == 0; calls++) {
            sprintf(name, "%d.bin", calls % 30);
            if (calls < 100) {
                CHECK(FATXWriteFile(partition, FATX_ROOT_FAT_CLUSTER, name, data, 1 + calls * 900));
            }
            sprintf(name, "%d.bin", (calls * 7) % 30);
            if (calls % 3 == 0 && FATXFind(partition, FATX_ROOT_FAT_CLUSTER, name, &file) == 1) {
                CHECK(FATXDelete(partition, FATX_ROOT_FAT_CLUSTER, &file));
            }
        }
        CHECK(result == 1 && calls > 10 && size == countFreeSpace(letters[i]) && size > 0);

        before = size;
        CHECK(FATXWriteFile(partition, FATX_ROOT_FAT_CLUSTER, "last.bin", data, 50000) && FATXGetFreeSpace(partition, 0, &size) == 1);
        CHECK(size == before - 4 * 16384 && size == countFreeSpace(letters[i]));
        CHECK(FATXFind(partition, FATX_ROOT_FAT_CLUSTER, "last.bin", &file) == 1 && FATXDelete(partition, FATX_ROOT_FAT_CLUSTER, &file));
        CHECK(FATXGetFreeSpace(partition, 0, &size) == 1 && size == before && size == countFreeSpace(letters[i]));
        CloseFATXPartition(partition);
    }
    CHECK(isDriveValid(false));

    // Counted while a file is written: its clusters are only marked in memory until it's finished
    partition = FATXOpenDrive(0, 'E');
    before    = countFreeSpace('E');
    CHECK(FATXStartFile(partition, FATX_ROOT_FAT_CLUSTER, "new.bin", &newFile) && FATXAppend(&newFile, data, 5 * 16384));
    CHECK(partition->isChainMapChanged && countFreeSpace('E') == before);
    CHECK(FATXGetFreeSpace(partition, 0xffffffff, &size) == 1 && size == before - 5 * 16384);
    CHECK(FATXFinishFile(&newFile) && FATXGetFreeSpace(partition, 0, &size) == 1 && size == countFreeSpace('E'));
    CloseFATXPartition(partition);

    partition      = FATXOpenDrive(0, 'E');
    xbox.diskFails = true;
    CHECK(FATXGetFreeSpace(partition, 5000, &size) == -1);
    xbox.diskFails = false;
    CHECK(FATXGetFreeSpace(partition, 5000, &size) == 0 && FATXGetFreeSpace(partition, 0xffffffff, &size) == 1 && size == countFreeSpace('E'));
    CloseFATXPartition(partition);
}

static void testFormatExtended(void) {
    // In sectors. FATX16, FATX32, and one with bigger clusters
    static const uint64_t sizes[] = {1000000, 16777216, 0x20000001};

    startTest("FATX: formatted F: and G:, and the partition table");
    for (int i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        const uint64_t     startG = SECTOR_EXTEND + sizes[i];
        uint8_t            sector[512];
        XboxPartitionTable table;

        resetXbox(NO_MODCHIP, false);
        fillData(i);
        driveInfo[0].sectorCount = startG + sizes[0];
        FATXFormatExtendedDrive(0, 5, SECTOR_EXTEND, sizes[i]);
        CHECK(FATXOpenDrive(0, 'G') == NULL);
        FATXFormatExtendedDrive(0, 6, startG, sizes[0]); // Keeps F:
        checkNewPartition(FATXOpenDrive(0, 'F'), 'F');
        checkNewPartition(FATXOpenDrive(0, 'G'), 'G');

        CHECK(sizeof(table) == sizeof(sector)); // It's written as a whole sector
        hostReadDisk(0, &table, sizeof(table));
        CHECK(FATXCheckMBR(0) && driveInfo[0].hasPartitionTable);
        CHECK(table.TableEntries[5].LBAStart == SECTOR_EXTEND && table.TableEntries[5].LBASize == sizes[i]);
        CHECK(table.TableEntries[6].LBAStart == startG && table.TableEntries[6].LBASize == sizes[0]);
    }

    resetXbox(NO_MODCHIP, false);
    FATXFormatExtendedDrive(0, XboxPartitionTableEntryCount, SECTOR_EXTEND, 1000000);
    CHECK(contains(screen, "out of bounds") && contains(screen, "[ ok ]") == false);
    CHECK(driveInfo[0].hasPartitionTable == false);
}

// What the Xbox kernel expects: an entry for each cluster and one more, rounded up to 4KB
static void testChainMapSizes(void) {
    static const struct {
        uint64_t size; // In sectors
        uint32_t chainMapSize;
    } drives[] = {
        {     0xffed * 32ULL + 31,  0x20000}, // The last FATX16 size
        {     0xffee * 32ULL + 31,  0x20000},
        {          0xffef * 32ULL,  0x40000}, // The first FATX32 size
        {1024 * 1024 * 32ULL - 32, 0x400000},
        {     1024 * 1024 * 32ULL, 0x401000}, // One more entry doesn't fit
        {                16777216, 0x201000},
    };

    startTest("FATX: size of the cluster chain map");
    for (int i = 0; i < sizeof(drives) / sizeof(drives[0]); i++) {
        FATXPartition* partition;
        uint8_t        root;

        resetXbox(NO_MODCHIP, false);
        fillData(i);
        driveInfo[0].sectorCount = SECTOR_EXTEND + drives[i].size + SECTORS_PER_4KB;
        FATXFormatExtendedDrive(0, 5, SECTOR_EXTEND, drives[i].size);
        // The root folder is 0xff, and right after the chain map
        hostReadDisk((uint64_t)SECTOR_EXTEND * 512 + FATX_PARTITION_HEADERSIZE + drives[i].chainMapSize - 1, &root, 1);
        CHECK(root == 0);
        hostReadDisk((uint64_t)SECTOR_EXTEND * 512 + FATX_PARTITION_HEADERSIZE + drives[i].chainMapSize, &root, 1);
        CHECK(root == 0xff);
        partition = FATXOpenDrive(0, 'F');
        CHECK(partition != NULL && partition->chainMapEntrySize == (drives[i].size < 0xffef * 32ULL ? 2 : 4));
        checkNewPartition(partition, 'F');
    }

    resetXbox(NO_MODCHIP, false);
    driveInfo[0].sectorCount = SECTOR_EXTEND + 1000;
    FATXFormatExtendedDrive(0, 5, SECTOR_EXTEND, 64);
    CHECK(contains(screen, "too small") && driveInfo[0].hasPartitionTable == false);
}

static bool readTable(uint64_t sector, XboxPartitionTable* table) {
    hostReadDisk(sector * 512, table, sizeof(*table));
    return memcmp(table->Magic, LBA48_Partition_Table_Magic, LBA48_Partition_Table_Magic_Size) == 0;
}

static bool isSameButVersion(const XboxPartitionTable* a, const XboxPartitionTable* b) {
    return memcmp(a->TableEntries, b->TableEntries, sizeof(a->TableEntries)) == 0;
}

// BIOSes with the Titan patch only use the copy at the end of the drive
static void testTableCopies(void) {
    static const struct {
        uint32_t extraSectors; // After SECTOR_EXTEND
        uint32_t physicalSize;
        uint32_t tableSector; // Also after SECTOR_EXTEND
    } drives[] = {
        {4000000,  512, 3999999},
        {4000003,  512, 4000002},
        {4000000, 4096, 3999992}, // The first sector of the last 4KB block
        {4000003, 4096, 3999992},
    };
    static const uint8_t zeros[512];
    XboxPartitionTable   start, end;

    startTest("FATX: both copies of the partition table");
    for (int i = 0; i < sizeof(drives) / sizeof(drives[0]); i++) {
        const uint64_t tableSector = SECTOR_EXTEND + drives[i].tableSector;
        uint64_t       usableEnd;

        resetXbox(NO_MODCHIP, false);
        fillData(i);
        driveInfo[0].sectorCount        = SECTOR_EXTEND + drives[i].extraSectors;
        driveInfo[0].physicalSectorSize = drives[i].physicalSize;
        usableEnd                       = FATXGetUsableEnd(0);
        CHECK(usableEnd <= tableSector && tableSector - usableEnd < SECTORS_PER_4KB && usableEnd % SECTORS_PER_4KB == 0);

        CHECK(FATXCheckMBR(0) == false);
        FATXFormatExtendedDrive(0, 5, SECTOR_EXTEND, usableEnd - SECTOR_EXTEND);
        CHECK(readTable(0, &start) && start.Version == TABLE_VERSION_32BIT);
        CHECK(readTable(tableSector, &end) && end.Version == TABLE_VERSION_TITAN);
        CHECK(isSameButVersion(&start, &end));

        // Only the copy at the end, like the drives of these BIOSes
        hostWriteDisk(0, zeros, sizeof(zeros));
        CHECK(FATXCheckMBR(0));
        checkNewPartition(FATXOpenDrive(0, 'F'), 'F');
        CHECK(FATXOpenDrive(0, 'G') == NULL);

        // It's not a table if a partition ends after the drive
        end.TableEntries[5].LBASize += 1000;
        hostWriteDisk(tableSector * 512, &end, sizeof(end));
        CHECK(FATXCheckMBR(0) == false);
        // Or if they overlap
        end.TableEntries[5].LBASize -= 1000;
        end.TableEntries[5].LBAStart -= 8;
        hostWriteDisk(tableSector * 512, &end, sizeof(end));
        CHECK(FATXCheckMBR(0) == false);
    }

    // A partition that uses the whole drive, from an older version. Its last sector isn't touched.
    resetXbox(NO_MODCHIP, false);
    driveInfo[0].sectorCount = SECTOR_EXTEND + 4000000;
    FATXFormatExtendedDrive(0, 5, SECTOR_EXTEND, 4000000);
    CHECK(readTable(0, &start) && readTable(SECTOR_EXTEND + 3999999, &end) == false);
    checkNewPartition(FATXOpenDrive(0, 'F'), 'F');

    // Only the standard partitions: the last sector is a part of E:
    resetXbox(NO_MODCHIP, false);
    FATXSetInitMBR(0);
    CHECK(readTable(0, &start) && readTable(SECTOR_EXTEND - 1, &end) == false);

    // Sector 0 isn't changed if the other copy can't be written
    resetXbox(NO_MODCHIP, false);
    driveInfo[0].sectorCount = SECTOR_EXTEND + 4000000;
    xbox.writesLeft          = 0;
    FATXSetInitMBR(0);
    CHECK(contains(screen, "[ !! ]") && driveInfo[0].hasPartitionTable == false);
    xbox.writesLeft = -1;
    CHECK(readTable(0, &start) == false);

    // More than 32 bits
    resetXbox(NO_MODCHIP, false);
    driveInfo[0].sectorCount = 0x180000000ULL;
    FATXFormatExtendedDrive(0, 5, SECTOR_EXTEND, FATXGetUsableEnd(0) - SECTOR_EXTEND);
    CHECK(readTable(0, &start) && start.Version == TABLE_VERSION_48BIT);
    CHECK(readTable(0x17fffffffULL, &end) && end.Version == TABLE_VERSION_TITAN && isSameButVersion(&start, &end));
}

// Everything in "Large HDD format"
static void testFormatMenu(void) {
    static const uint64_t totals[]        = {490234752, 976773168, 0x180000003ULL};
    static const uint32_t physicalSizes[] = {512, 4096};

    startTest("FATX: F: and G: from the menu leave room for the partition table");
    for (int i = 0; i < 3 * 3 * 2; i++) {
        const int                      option = i % 3;
        uint8_t                        drive  = 0;
        const uint64_t                 total  = totals[i / 3 % 3];
        XboxPartitionTable             start, end;
        const XboxPartitionTableEntry *f = &start.TableEntries[5], *g = &start.TableEntries[6];
        uint64_t                       endF, endG;

        resetXbox(NO_MODCHIP, false);
        fillData(i);
        driveInfo[0].sectorCount        = total;
        driveInfo[0].physicalSectorSize = physicalSizes[i / 9];
        if (option == 0) {
            FormatOnlyF(&drive);
        } else if (option == 1) {
            FormatEqualFAndG(&drive);
        } else {
            Format120GBFAndG(&drive);
        }

        CHECK(contains(screen, "[ !! ]") == false);
        CHECK(readTable(0, &start) && readTable(physicalSizes[i / 9] == 512 ? total - 1 : (total & ~7ULL) - 8, &end));
        CHECK(isSameButVersion(&start, &end));
        endF = (((uint64_t)f->LBAStart_high << 32) | f->LBAStart) + (((uint64_t)f->LBASize_high << 32) | f->LBASize);
        endG = (((uint64_t)g->LBAStart_high << 32) | g->LBAStart) + (((uint64_t)g->LBASize_high << 32) | g->LBASize);
        CHECK(f->LBAStart == SECTOR_EXTEND && (option == 0 ? endF : endG) == FATXGetUsableEnd(0));
        checkNewPartition(FATXOpenDrive(0, 'F'), 'F');
        if (option == 0) {
            CHECK(g->Flags == 0 && FATXOpenDrive(0, 'G') == NULL);
        } else {
            CHECK(endF == (((uint64_t)g->LBAStart_high << 32) | g->LBAStart));
            checkNewPartition(FATXOpenDrive(0, 'G'), 'G');
        }
    }
}

static FATXPartition* openEntry(const XboxPartitionTableEntry* entry) {
    return OpenFATXPartition(0, entry->LBAStart, (uint64_t)entry->LBASize * 512);
}

// F: to N:, each formatted on its own
static void testFormatExisting(void) {
    const uint32_t     size  = 1000000;
    uint8_t            drive = 0;
    XboxPartitionTable table, after;

    startTest("FATX: format the partitions that are in the table");
    resetXbox(NO_MODCHIP, false);
    fillData(5);
    driveInfo[0].sectorCount = SECTOR_EXTEND + 10 * size;
    for (int i = FATX_FIRST_EXTENDED_PARTITION; i < XboxPartitionTableEntryCount; i++) {
        FATXFormatExtendedDrive(0, i, SECTOR_EXTEND + (i - FATX_FIRST_EXTENDED_PARTITION) * size, size);
    }
    CHECK(readTable(0, &table));
    for (int i = FATX_FIRST_EXTENDED_PARTITION; i < XboxPartitionTableEntryCount; i++) {
        CHECK(FATXIsExtendedPartition(0, &table, i));
        checkNewPartition(openEntry(&table.TableEntries[i]), 'F' + i - 5); // Leaves a file in it
    }

    for (int i = FATX_FIRST_EXTENDED_PARTITION; i < XboxPartitionTableEntryCount; i++) {
        DirEntry entry;

        clearScreen();
        FATXFormatExistingDrive(0, i);
        CHECK(contains(screen, "[ ok ]") && contains(screen, "[ !! ]") == false);
        for (int j = i + 1; j < XboxPartitionTableEntryCount; j++) { // Still have it
            FATXPartition* partition = openEntry(&table.TableEntries[j]);
            CHECK(partition != NULL && FATXReadDir(partition, FATX_ROOT_FAT_CLUSTER, &entry, 1) == 1);
            CloseFATXPartition(partition);
        }
        checkNewPartition(openEntry(&table.TableEntries[i]), 'F' + i - 5);
    }
    CHECK(readTable(0, &after) && memcmp(&table, &after, sizeof(table)) == 0);

    // Nothing is written if the entry can't be right
    xbox.writesLeft = 1000000;
    for (int i = 0; i < 6; i++) {
        after                              = table;
        XboxPartitionTableEntry* entry     = &after.TableEntries[7];
        uint8_t                  partition = 7;

        switch (i) {
        case 0:
            entry->Flags = 0;
            break;
        case 1:
            entry->LBASize = 0;
            break;
        case 2:
            entry->LBAStart = SECTOR_STORE;
            break;
        case 3:
            entry->LBASize = 9 * size;
            break; // Past the end
        case 4:
            partition = 1;
            break; // C:
        case 5:
            partition = XboxPartitionTableEntryCount;
            break;
        }
        hostWriteDisk(0, &after, sizeof(after));
        clearScreen();
        CHECK(FATXIsExtendedPartition(0, &after, partition) == false);
        FATXFormatExistingDrive(0, partition);
        CHECK(contains(screen, "Partition not found") && xbox.writesLeft == 1000000);
    }
    xbox.writesLeft = -1;
    hostWriteDisk(0, &table, sizeof(table));

    // A new partition removes the ones it overlaps, and only those
    FATXFormatExtendedDrive(0, 6, SECTOR_EXTEND + size, 2 * size);
    CHECK(readTable(0, &after) && FATXIsExtendedPartition(0, &after, 5) && FATXIsExtendedPartition(0, &after, 6));
    CHECK(FATXIsExtendedPartition(0, &after, 7) == false && after.TableEntries[7].LBASize == 0 && FATXIsExtendedPartition(0, &after, 8));
    CHECK(memcmp(&table, &after, offsetof(XboxPartitionTable, TableEntries[5])) == 0);
    FormatOnlyF(&drive);
    CHECK(readTable(0, &after) && FATXIsExtendedPartition(0, &after, 5));
    for (int i = 6; i < XboxPartitionTableEntryCount; i++) {
        CHECK(after.TableEntries[i].Flags == 0 && after.TableEntries[i].LBASize == 0);
    }
}

static void eraseTables(void) {
    const uint64_t total      = driveInfo[0].sectorCount;
    const uint8_t  zeros[512] = {0};

    hostWriteDisk(0, zeros, sizeof(zeros));
    hostWriteDisk((total - 1) * 512, zeros, sizeof(zeros));
    hostWriteDisk(((total & ~7ULL) - 8) * 512, zeros, sizeof(zeros));
    driveInfo[0].hasPartitionTable = false;
}

static uint64_t startOf(const XboxPartitionTableEntry* entry) {
    return ((uint64_t)entry->LBAStart_high << 32) | entry->LBAStart;
}

static uint64_t endOf(const XboxPartitionTableEntry* entry) {
    return startOf(entry) + (((uint64_t)entry->LBASize_high << 32) | entry->LBASize);
}

static void addFile(char drive, const char* name) {
    FATXPartition* partition = FATXOpenDrive(0, drive);

    CHECK(partition != NULL && FATXWriteFile(partition, FATX_ROOT_FAT_CLUSTER, name, data, 50000));
    CloseFATXPartition(partition);
}

static bool hasFile(char drive, const char* name) {
    FATXPartition* partition = FATXOpenDrive(0, drive);
    DirEntry       file;
    const bool     isFound = partition != NULL && FATXFind(partition, FATX_ROOT_FAT_CLUSTER, name, &file) == 1;

    CloseFATXPartition(partition);
    return isFound;
}

// F: with sizeF sectors, up to the end if it's 0. G: starts after the gap. Returns where the last one ends.
static uint64_t formatLayout(uint64_t sizeF, uint32_t gap, bool isWholeDrive) {
    const uint64_t end = isWholeDrive ? driveInfo[0].sectorCount : FATXGetUsableEnd(0);

    FATXFormatExtendedDrive(0, 5, SECTOR_EXTEND, sizeF != 0 ? sizeF : end - SECTOR_EXTEND);
    if (sizeF != 0) {
        FATXFormatExtendedDrive(0, 6, SECTOR_EXTEND + sizeF + gap, end - SECTOR_EXTEND - sizeF - gap);
    }
    return end;
}

// The tables are lost, F: and G: aren't
static void testFindTable(void) {
    static const uint64_t totals[] = {156301488, 490234752, 976773168, 976773171, 0x180000003ULL};
    XboxPartitionTable    table, start, end;
    uint8_t               drive = 0;

    startTest("FATX: a new partition table for the F: and G: on the drive");
    for (int i = 0; i < 5 * 2 * 4 * 3; i++) {
        const uint64_t total    = totals[i % 5];
        const bool     isOld    = i / 5 % 2; // Up to the last sector, and split in the middle
        const int      layout   = i / 10 % 4;
        const int      contents = i / 40; // Files in both, only in the last one, or none
        const uint64_t half     = isOld ? (total - SECTOR_EXTEND + 1) / 2 : ((FATXGetUsableEnd(0) - SECTOR_EXTEND) / 2) & ~7ULL;
        uint64_t       sizeF    = 0, last;

        resetXbox(NO_MODCHIP, false);
        fillData(i);
        driveInfo[0].sectorCount = total;
        switch (layout) {
        case 1:
            sizeF = isOld ? half : ((FATXGetUsableEnd(0) - SECTOR_EXTEND) / 2) & ~7ULL;
            break;
        case 2:
            sizeF = LBASIZE_137GB;
            break;
        case 3:
            sizeF = LBASIZE_1024GB;
            break;
        }
        if (SECTOR_EXTEND + sizeF + 1000000 > total) {
            continue;
        }

        // Something else was on it before
        formatLayout(sizeF == 0 && total > 0x0FFFFFFF + 1000000 ? LBASIZE_137GB : 0, 0, false);
        addFile('F', "old.bin");
        last = formatLayout(sizeF, isOld && i % 2, isOld);
        if (contents == 0) {
            addFile('F', "f.bin");
        }
        if (contents < 2 && sizeF != 0) {
            addFile('G', "g.bin");
        }

        eraseTables();
        CHECK(FATXIsTableMissing(0) && FATXCheckMBR(0) == false && FATXFindTable(0, &table));
        CHECK(startOf(&table.TableEntries[5]) == SECTOR_EXTEND && (table.TableEntries[6].Flags != 0) == (sizeF != 0));
        if (sizeF != 0) {
            CHECK(endOf(&table.TableEntries[5]) == SECTOR_EXTEND + sizeF + (isOld && i % 2));
            CHECK(startOf(&table.TableEntries[6]) == endOf(&table.TableEntries[5]));
        }
        CHECK(endOf(&table.TableEntries[sizeF != 0 ? 6 : 5]) == FATXGetUsableEnd(0) || (isOld && endOf(&table.TableEntries[sizeF != 0 ? 6 : 5]) == last));
        CHECK(hasFile('F', "f.bin") == (contents == 0) && hasFile('F', "old.bin") == false); // The same without a table

        clearScreen();
        WritePartitionTable(&drive);
        CHECK(contains(screen, "Write this partition table?") && contains(screen, "[ ok ]") && contains(screen, contents == 0 ? "MB, 1 item" : "MB, empty"));
        CHECK(readTable(0, &start) && isSameButVersion(&start, &table) && FATXIsTableMissing(0) == false && driveInfo[0].hasPartitionTable);
        CHECK(readTable(total - 1, &end) && isSameButVersion(&end, &table) && end.Version == TABLE_VERSION_TITAN);
        CHECK(hasFile('F', "f.bin") == (contents == 0) && hasFile('G', "g.bin") == (contents < 2 && sizeF != 0));
    }
}

static void testWriteTable(void) {
    const uint64_t     total      = 976773168;
    const uint32_t     used       = 0xFFFFFFFF;
    const uint8_t      zeros[512] = {0};
    XboxPartitionTable table, before;
    FATXPartition*     partition;
    uint8_t            drive = 0;

    startTest("FATX: write the partition table, or leave the drive as it is");
    resetXbox(NO_MODCHIP, false);
    driveInfo[0].sectorCount = total;
    CHECK(FATXIsTableMissing(0) == false); // Not an Xbox drive
    formatLayout(LBASIZE_137GB, 0, false);
    addFile('G', "g.bin");
    CHECK(readTable(0, &before));

    // The other copy is still there. It's used as it is, also when it has more partitions.
    before.TableEntries[6].LBASize -= 4000000;
    before.TableEntries[7]          = before.TableEntries[6];
    before.TableEntries[7].LBAStart = endOf(&before.TableEntries[6]);
    before.TableEntries[7].LBASize  = 4000000;
    hostWriteDisk((total - 1) * 512, &before, sizeof(before));
    hostWriteDisk(0, zeros, sizeof(zeros));
    clearScreen();
    WritePartitionTable(&drive);
    CHECK(contains(screen, "F: 123438MB, empty") && contains(screen, "G: ") && contains(screen, "H: 1953MB, unreadable") && contains(screen, "[ ok ]"));
    CHECK(readTable(0, &table) && isSameButVersion(&table, &before));

    // Refused, unreadable, or it can't be written
    eraseTables();
    clearScreen();
    isDialogRefused = true;
    xbox.writesLeft = 1000;
    WritePartitionTable(&drive);
    isDialogRefused = false;
    CHECK(xbox.writesLeft == 1000 && contains(screen, "[") == false);
    xbox.diskFails = true;
    WritePartitionTable(&drive);
    CHECK(xbox.writesLeft == 1000 && contains(screen, "nothing was written") && contains(screen, "[ ok ]") == false);
    xbox.diskFails = false;
    for (int i = 0; i < 2; i++) {
        clearScreen();
        xbox.writesLeft = i;
        WritePartitionTable(&drive);
        CHECK(contains(screen, "[ !! ]") && contains(screen, "[ ok ]") == false && FATXIsTableMissing(0));
    }
    xbox.writesLeft = -1;
    CHECK(hasFile('G', "g.bin"));

    // Any sector that tells where F: and G: are can be the bad one
    for (int i = 0; i < 3; i++) {
        resetXbox(NO_MODCHIP, false);
        driveInfo[0].sectorCount = total;
        formatLayout(i == 2 ? 0 : LBASIZE_137GB, 0, false);
        partition = FATXOpenDrive(0, 'F');
        CHECK(partition != NULL);
        xbox.badSector = i == 0 ? SECTOR_EXTEND + LBASIZE_137GB : i == 1 ? SECTOR_EXTEND
                                                                         : SECTOR_EXTEND + partition->cluster1Address / 512;
        CloseFATXPartition(partition);
        eraseTables();
        clearScreen();
        WritePartitionTable(&drive);
        CHECK(contains(screen, "nothing was written") && contains(screen, "[ ok ]") == false && FATXIsTableMissing(0));
    }

    // F: goes up to the last sector, and a file is there: only sector 0 is written
    resetXbox(NO_MODCHIP, false);
    for (uint64_t sectors = 4000000; sectors < 4000064; sectors++) {
        driveInfo[0].sectorCount = SECTOR_EXTEND + sectors;
        formatLayout(0, 0, true);
        eraseTables();
        partition = FATXOpenDrive(0, 'F');
        CHECK(partition != NULL);
        const uint32_t lastCluster = (partition->partitionSize - partition->cluster1Address) / partition->clusterSize;
        const uint32_t lastOfWhole = (sectors * 512 - partition->cluster1Address) / partition->clusterSize;
        hostWriteDisk((uint64_t)SECTOR_EXTEND * 512 + FATX_PARTITION_HEADERSIZE + (uint64_t)lastOfWhole * partition->chainMapEntrySize, &used, partition->chainMapEntrySize);
        CloseFATXPartition(partition);
        CHECK(FATXFindTable(0, &table));
        CHECK(endOf(&table.TableEntries[5]) == (lastCluster == lastOfWhole ? FATXGetUsableEnd(0) : SECTOR_EXTEND + sectors));
        WritePartitionTable(&drive);
        CHECK(readTable(0, &before) && readTable(SECTOR_EXTEND + sectors - 1, &before) == (lastCluster == lastOfWhole));
    }

    // Only C: and E:
    resetXbox(NO_MODCHIP, false);
    formatDisk();
    clearScreen();
    WritePartitionTable(&drive);
    CHECK(contains(screen, "F: not found") && contains(screen, "G: not found") && contains(screen, "[ ok ]") && readTable(0, &table));
    CHECK(table.TableEntries[5].Flags == 0 && table.TableEntries[0].Flags == PE_PARTFLAGS_IN_USE);
}

static void formatC(void) {
    FATXFormatDriveC(0, true);
}

static void formatE(void) {
    FATXFormatDriveE(0, true);
}

static void formatCache(void) {
    FATXFormatCacheDrives(0, true);
}

static void formatF(void) {
    driveInfo[0].sectorCount = SECTOR_EXTEND + 16777216;
    FATXFormatExtendedDrive(0, 5, SECTOR_EXTEND, 16777216);
}

static void testFormatFailures(void) {
    static void (*const formats[])(void) = {formatC, formatE, formatCache, formatF};
    static const char warning[]          = "[ !! ]\n";

    startTest("FATX: formatting stops at the first write error");
    for (int i = 0; i < sizeof(formats) / sizeof(formats[0]); i++) {
        for (int writes = 0;; writes++) {
            const char* firstWarning;

            resetXbox(NO_MODCHIP, false);
            driveInfo[0].isFATX = true; // Skips the 1024 writes of the BRFR area
            xbox.writesLeft     = writes;
            formats[i]();
            if (xbox.writesLeft > 0) {
                CHECK(contains(screen, "[ !! ]") == false);
                break; // It had enough
            }
            firstWarning = strstr(screen, warning);
            if (firstWarning == NULL) {
                continue; // Exactly enough
            }
            CHECK(strcmp(firstWarning, warning) == 0); // Nothing after it
        }
    }

    // Not a single partition without the BRFR area
    for (int i = 0; i < sizeof(formats) / sizeof(formats[0]); i++) {
        resetXbox(NO_MODCHIP, false);
        xbox.writesLeft = 10;
        formats[i]();
        CHECK(contains(screen, "[ !! ]") && contains(screen, "[ ok ]") == false);
        CHECK(driveInfo[0].isFATX == false);
    }
}

static void testFileSizes(void) {
    static const uint32_t sizes[] = {1, 511, 512, 513, 16383, 16384, 16385, 100000, 16384 * 4, 20};

    startTest("FATX: files of any size, replacing the previous one");
    resetXbox(NO_MODCHIP, false);
    formatDisk();
    for (int i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        fillData(i);
        CHECK(writeE(FATX_ROOT_FAT_CLUSTER, "test.bin", sizes[i]));
        CHECK(isSameE("test.bin", sizes[i]));
        CHECK(isDriveValid(false));
    }
}

static void testFolders(void) {
    static DirEntry entries[400];
    FATXPartition*  partition;
    char            name[60];
    int             folder, count;

    startTest("FATX: folders, with more files than fit in a cluster");
    resetXbox(NO_MODCHIP, false);
    formatDisk();
    fillData(1);
    partition = FATXOpenDrive(0, 'E');
    folder    = FATXMakeDir(partition, FATX_ROOT_FAT_CLUSTER, "XBlast");
    CHECK(folder > FATX_ROOT_FAT_CLUSTER);
    CHECK(FATXMakeDir(partition, FATX_ROOT_FAT_CLUSTER, "xblast") == folder); // Already exists
    folder = FATXMakeDir(partition, folder, "many");
    for (int i = 0; i < 300; i++) {
        sprintf(name, "file %d.bin", i);
        CHECK(FATXWriteFile(partition, folder, name, &data[i], 10));
    }
    count = FATXReadDir(partition, folder, entries, 400);
    CHECK(count == 300);

    memset(name, 'n', sizeof(name));
    name[FATX_FILENAME_MAX] = '\0';
    CHECK(FATXWriteFile(partition, folder, name, data, 10));
    name[FATX_FILENAME_MAX]     = 'n';
    name[FATX_FILENAME_MAX + 1] = '\0';
    CHECK(FATXWriteFile(partition, folder, name, data, 10) == false);
    CloseFATXPartition(partition);

    CHECK(isSameE("\\XBlast\\many\\file 0.bin", 10));
    CHECK(isDriveValid(false));
}

// The cluster of the file, or -1 if it isn't found
static int findPath(FATXPartition* partition, int folder, const char* path) {
    char         text[120];
    FATXFILEINFO file;

    strcpy(text, path);
    return FATXFindFile(partition, text, folder, &file) && file.fileSize == 10 ? file.clusterId : -1;
}

static void testPaths(void) {
    static const char* const found[]    = {"\\Games\\Halo\\save.bin", "/Games/Halo/save.bin", "Games\\Halo/save.bin", "\\\\/Games/Halo/save.bin", "gAMES/HALO/SAVE.BIN"};
    static const char* const notFound[] = {
        "",
        "\\",
        "\\Games\\Halo\\save.bi",
        "\\Games\\Halo\\save.binn",
        "\\Games\\Halo\\save.bin\\", // A file isn't a folder
        "\\Games\\Halo\\save.bin\\save.bin",
        "\\Games\\Halo", // And the other way around
        "\\Games\\Halo\\",
        "\\Games\\\\Halo\\save.bin",
        "\\Games\\save.bin",
        "\\Nothing\\Halo\\save.bin",
        "\\save.bin",
    };
    FATXPartition* partition;
    char           name[130] = "\\Games\\";
    int            games, halo, cluster;
    DirEntry       file;

    startTest("FATX: finding files by their path");
    resetXbox(NO_MODCHIP, false);
    formatDisk();
    fillData(1);
    partition = FATXOpenDrive(0, 'E');
    games     = FATXMakeDir(partition, FATX_ROOT_FAT_CLUSTER, "Games");
    halo      = FATXMakeDir(partition, games, "Halo");
    CHECK(FATXWriteFile(partition, halo, "save.bin", data, 10) && FATXFind(partition, halo, "save.bin", &file) == 1);
    cluster = file.start;

    for (int i = 0; i < sizeof(found) / sizeof(found[0]); i++) {
        CHECK(findPath(partition, FATX_ROOT_FAT_CLUSTER, found[i]) == cluster);
    }
    for (int i = 0; i < sizeof(notFound) / sizeof(notFound[0]); i++) {
        CHECK(findPath(partition, FATX_ROOT_FAT_CLUSTER, notFound[i]) == -1);
    }
    CHECK(findPath(partition, games, "Halo\\save.bin") == cluster && findPath(partition, halo, "save.bin") == cluster);

    // The longest name, for a folder and a file, and one that is too long
    memset(&name[7], 'n', FATX_FILENAME_MAX);
    games = FATXMakeDir(partition, games, &name[7]);
    CHECK(games != -1 && FATXWriteFile(partition, games, &name[7], data, 10));
    name[7 + FATX_FILENAME_MAX] = '\\';
    memset(&name[8 + FATX_FILENAME_MAX], 'N', FATX_FILENAME_MAX);
    CHECK(findPath(partition, FATX_ROOT_FAT_CLUSTER, name) > cluster);
    name[8 + 2 * FATX_FILENAME_MAX] = 'N';
    CHECK(findPath(partition, FATX_ROOT_FAT_CLUSTER, name) == -1);

    // In the second cluster of the folder, after deleted files
    for (int i = 0; i < 300; i++) {
        sprintf(name, "file %d.bin", i);
        CHECK(FATXWriteFile(partition, halo, name, data, 10));
        if (i % 3 == 0) {
            CHECK(FATXFind(partition, halo, name, &file) == 1 && FATXDelete(partition, halo, &file) && findPath(partition, halo, name) == -1);
        }
    }
    CHECK(findPath(partition, FATX_ROOT_FAT_CLUSTER, "\\Games\\Halo\\file 299.bin") > cluster);

    // A damaged folder that never ends: its last cluster is followed by the first one
    cluster = halo;
    for (int i = 300; nextCluster(cluster) < 0xFFFFFFF8 || i % 256 != 0; i++) {
        sprintf(name, "file %d.bin", i);
        CHECK(FATXWriteFile(partition, halo, name, data, 10));
        while (nextCluster(cluster) < 0xFFFFFFF8) {
            cluster = nextCluster(cluster);
        }
    }
    hostWriteDisk(E_START + FATX_PARTITION_HEADERSIZE + (uint64_t)cluster * 4, &halo, 4);
    CloseFATXPartition(partition);
    partition = FATXOpenDrive(0, 'E');
    CHECK(findPath(partition, halo, "nothing") == -1 && findPath(partition, halo, "save.bin") != -1);
    CloseFATXPartition(partition);
}

static void testFailures(void) {
    startTest("FATX: a drive that stops writing doesn't lose the previous file");
    for (int writes = 0; writes < 200; writes++) {
        bool written;

        resetXbox(NO_MODCHIP, false);
        formatDisk();
        fillData(1);
        writeE(FATX_ROOT_FAT_CLUSTER, "test.bin", 20000);

        fillData(2);
        xbox.writesLeft = writes;
        written         = writeE(FATX_ROOT_FAT_CLUSTER, "test.bin", 40000);
        xbox.writesLeft = -1;
        CHECK(isDriveValid(true));
        if (written) {
            CHECK(writes >= 3 + 1 + 1); // 3 clusters, the chain map and the folder entry
            CHECK(isSameE("test.bin", 40000));
            return;
        }
        fillData(1);
        if (isSameE("test.bin", 20000) == false) {
            fillData(2);
            CHECK(isSameE("test.bin", 40000));
        }
    }
    CHECK(false); // Never worked
}

static bool isSame(char drive, const char* name, uint32_t size) {
    FATXPartition* partition = FATXOpenDrive(0, drive);
    FATXFILEINFO   file;
    bool           same = false;

    if (LoadFATXFile(partition, name, &file)) {
        same = file.fileSize == size && memcmp(file.buffer, data, size) == 0;
        free(file.buffer);
    }
    CloseFATXPartition(partition);
    return same;
}

// 1 if it's in the root folder
static int findRoot(char drive, const char* name, DirEntry* result) {
    FATXPartition* partition = FATXOpenDrive(0, drive);
    const int      found     = FATXFind(partition, FATX_ROOT_FAT_CLUSTER, name, result);

    CloseFATXPartition(partition);
    return found;
}

static void testDelete(void) {
    const FileSource nothing = {0};
    FATXPartition*   partition;
    DirEntry         file, folder, other;
    int              root = FATX_ROOT_FAT_CLUSTER;

    startTest("FATX: deleting files and folders");
    resetXbox(NO_MODCHIP, false);
    formatDisk();
    fillData(4);
    partition = FATXOpenDrive(0, 'E');
    CHECK(FATXMakeDir(partition, root, "folder") != -1 && FATXFind(partition, root, "FOLDER", &folder) == 1 && folder.isDirectory);
    CHECK(FATXWriteFile(partition, folder.start, "one.bin", data, 100000) && FATXWriteFileFrom(partition, folder.start, "empty", &nothing, 0));
    CHECK(FATXFind(partition, folder.start, "empty", &file) == 1 && file.size == 0 && file.start == 0 && isDriveValid(false));

    CHECK(FATXDelete(partition, root, &folder) == false); // Not empty
    other = folder;
    strcpy(other.name, "nothing");
    CHECK(FATXDelete(partition, root, &other) == false && FATXFind(partition, root, "nothing", &other) == 0);
    CHECK(FATXDelete(partition, folder.start, &file) && FATXFind(partition, folder.start, "empty", &file) == 0);
    CHECK(FATXFind(partition, folder.start, "one.bin", &file) == 1);
    other = file;
    other.start++;
    CHECK(FATXDelete(partition, folder.start, &other) == false); // Not that one
    CHECK(FATXDelete(partition, folder.start, &file) && FATXDelete(partition, folder.start, &file) == false && isDriveValid(false));
    CHECK(FATXWriteFile(partition, folder.start, "two.bin", data, 100000) && FATXFind(partition, folder.start, "two.bin", &other) == 1);
    CHECK(other.start == file.start); // The space is used again
    CHECK(FATXDelete(partition, folder.start, &other) && FATXDelete(partition, root, &folder) && isDriveValid(false));

    // Names that the Xbox doesn't accept
    CHECK(FATXWriteFile(partition, root, "a:b", data, 10) == false && FATXWriteFile(partition, root, "..", data, 10) == false);
    CHECK(FATXMakeDir(partition, root, "what?") == -1 && FATXMakeDir(partition, root, "") == -1 && isDriveValid(false));

    // Read in parts
    CHECK(FATXWriteFile(partition, root, "parts.bin", data, 100001) && FATXFind(partition, root, "parts.bin", &file) == 1);
    for (uint32_t step = 512; step <= 65536; step *= 2) {
        FilePosition position = {0};

        memset(loaded, 0, sizeof(loaded));
        while (position.offset < file.size) {
            const uint32_t left = file.size - position.offset;
            if (FATXReadNext(partition, &file, &position, &loaded[position.offset], left < step ? left : step) == false) {
                CHECK(false);
                break;
            }
        }
        CHECK(memcmp(loaded, data, file.size) == 0 && FATXReadNext(partition, &file, &position, loaded, 1) == false);
    }
    CloseFATXPartition(partition);

    // The drive stops at any time
    for (int writes = 0; writes < 100; writes++) {
        bool isDeleted;

        resetXbox(NO_MODCHIP, false);
        formatDisk();
        writeE(root, "test.bin", 100000);
        findRoot('E', "test.bin", &file);
        partition       = FATXOpenDrive(0, 'E');
        xbox.writesLeft = writes;
        isDeleted       = FATXDelete(partition, root, &file);
        xbox.writesLeft = -1;
        CloseFATXPartition(partition);
        CHECK(isDriveValid(true) && (isDeleted || isSameE("test.bin", 100000)));
        CHECK(isDeleted == (writes > 0) && isDeleted == (findRoot('E', "test.bin", &file) == 0));
    }
    CHECK(isDriveValid(false));
}

// E: has CACHE, src, TDATA and UDATA
static void fillE(void) {
    FATXPartition*   partition;
    const FileSource nothing = {0};
    int              folder, inside;

    resetXbox(NO_MODCHIP, false);
    formatDisk();
    fillData(9);
    partition = FATXOpenDrive(0, 'E');
    folder    = FATXMakeDir(partition, FATX_ROOT_FAT_CLUSTER, "src");
    inside    = FATXMakeDir(partition, folder, "sub");
    CHECK(FATXWriteFile(partition, folder, "big.bin", data, 150000) && FATXWriteFileFrom(partition, folder, "empty", &nothing, 0));
    CHECK(FATXWriteFile(partition, inside, "small.bin", data, 5) && FATXMakeDir(partition, inside, "nothing") != -1);
    CloseFATXPartition(partition);
}

static bool hasSource(char drive) {
    FATXPartition* partition = FATXOpenDrive(0, drive);
    DirEntry       folder, inside, file;
    const bool     found = FATXFind(partition, FATX_ROOT_FAT_CLUSTER, "src", &folder) == 1 && FATXFind(partition, folder.start, "sub", &inside) == 1 &&
                       FATXFind(partition, inside.start, "nothing", &file) == 1 && file.isDirectory &&
                       FATXFind(partition, folder.start, "empty", &file) == 1 && file.size == 0;

    CloseFATXPartition(partition);
    return found && isSame(drive, "\\src\\big.bin", 150000) && isSame(drive, "\\src\\sub\\small.bin", 5);
}

static int countOf(const char* text, const char* part) {
    int count = 0;

    for (const char* found = strstr(text, part); found != NULL; found = strstr(found + 1, part)) {
        count++;
    }
    return count;
}

static void pressButtons(const char* pressed) {
    buttons = pressed;
    openFileExplorer(NULL);
    CHECK(*buttons == '\0');
}

static void testExplorer(void) {
    DirEntry file;

    startTest("File explorer: copy, move, delete and new folder");
    fillE();
    clearScreen();
    pressButtons("dAdA");
    CHECK(contains(screen, "Drives") && contains(screen, "E:\\src") && contains(screen, "[TDATA]") && contains(screen, "146 KB"));
    pressButtons("dAdABBB");       // Up to the drives, and then out
    pressButtons("ehdAehdAehBBB"); // Home and End: the same folder
    CHECK(contains(screen, "Drives"));

    SELECT("Copy to the other panel", pressButtons("rAldAdS"));
    CHECK(contains(menusShown, "<src>Copy to the other panel;Move to the other panel;Delete;New folder;"));
    CHECK(hasSource('C') && hasSource('E') && isDriveValid(false));

    // Never replaces anything
    SELECT("Copy to the other panel", pressButtons("rAldAdS"));
    CHECK(contains(screen, "already something of that name") && hasSource('C'));

    // On the same drive, into itself and into a folder that's in it
    SELECT("Copy to the other panel", pressButtons("rdAdAldAdS"));
    CHECK(contains(screen, "into itself") && isDriveValid(false));
    SELECT("Move to the other panel", pressButtons("rdAdAAldAdS"));
    CHECK(contains(screen, "into itself") && hasSource('E') && isDriveValid(false));
    // Into another one
    SELECT("Copy to the other panel", pressButtons("rdAAldAdS"));
    CHECK(isSameE("\\CACHE\\src\\sub\\small.bin", 5) && isSameE("\\CACHE\\src\\big.bin", 150000) && hasSource('E') && isDriveValid(false));

    // Only the drives on the other side: nowhere to copy to
    isDialogRefused = true;
    SELECT("Delete", pressButtons("dAdS"));
    CHECK(contains(menusShown, "<src>Delete;New folder;") && contains(screen, "Delete \"src\"?") && hasSource('E'));
    isDialogRefused = false;

    // The other panel is in the folder that gets deleted
    SELECT("Delete|New folder", (typedText = "after", pressButtons("rdAdAAldAdSrS")));
    CHECK(findRoot('E', "src", &file) == 0 && findRoot('E', "after", &file) == 1 && isDriveValid(false));
    SELECT("New folder", pressButtons("dAS"));
    CHECK(contains(screen, "already something of that name"));
    SELECT("New folder", (typedText = "a/b", pressButtons("dAS")));
    CHECK(contains(screen, "Unable to create this folder"));
    SELECT("New folder", (typedText = NULL, pressButtons("dAS")));

    // Back from C:, there it's the only folder
    SELECT("Move to the other panel", pressButtons("rdAlAS"));
    CHECK(findRoot('C', "src", &file) == 0 && hasSource('E') && isDriveValid(false));
    SELECT("Move to the other panel", pressButtons("rAldAddAdS"));
    CHECK(contains(menusShown, "<big.bin>") && isSame('C', "big.bin", 150000) && isSameE("\\src\\big.bin", 150000) == false && isDriveValid(false));

    startTest("File explorer: up and down go around");
    fillE();
    isDialogRefused = true;
    SELECT("Delete", pressButtons("dAuS"));
    CHECK(contains(menusShown, "<UDATA>Delete;"));
    SELECT("Delete", pressButtons("dAudS"));
    CHECK(contains(menusShown, "<CACHE>Delete;"));
    SELECT("Delete", pressButtons("dAddddS"));
    CHECK(contains(menusShown, "<CACHE>Delete;"));
    areButtonsHeld = true; // Stops at the ends
    SELECT("Delete", pressButtons("dAuS"));
    CHECK(contains(menusShown, "<CACHE>Delete;"));
    SELECT("Delete", pressButtons("dAddddS"));
    CHECK(contains(menusShown, "<UDATA>Delete;"));
    areButtonsHeld  = false;
    isDialogRefused = false;
    pressButtons("Audu"); // Nothing to select in an empty folder
    CHECK(contains(screen, "Empty folder"));

    startTest("File explorer: several files at once");
    fillE();
    // sub and big.bin, but not empty. The last X is for empty again.
    SELECT("Copy to the other panel", pressButtons("rAldAdAXXXXS"));
    CHECK(contains(menusShown, "<2 selected>Copy to the other panel;Move to the other panel;Delete;New folder;") && contains(screen, "* [sub]"));
    CHECK(isSame('C', "\\sub\\small.bin", 5) && isSame('C', "big.bin", 150000) && findRoot('C', "empty", &file) == 0);
    CHECK(hasSource('E') && isDriveValid(false));

    // big.bin is already there, so empty isn't copied either
    SELECT("Move to the other panel", pressButtons("rAldAdAdXXS"));
    CHECK(contains(screen, "already something of that name") && findRoot('C', "empty", &file) == 0 && hasSource('E'));

    // They stay selected if nothing was done. The cursor doesn't matter.
    isDialogRefused = true;
    SELECT("Delete|New folder", (typedText = NULL, pressButtons("rAXXuuSS")));
    CHECK(contains(screen, "Delete the 2 selected?") && contains(menusShown, "<2 selected>Delete;New folder;<2 selected>Delete;"));
    CHECK(findRoot('C', "sub", &file) == 1 && findRoot('C', "big.bin", &file) == 1);
    isDialogRefused = false;
    SELECT("Delete", pressButtons("rAXXS"));
    CHECK(findRoot('C', "sub", &file) == 0 && findRoot('C', "big.bin", &file) == 0);

    // Forgotten in another folder
    SELECT("Delete", pressButtons("rdAdXABS"));
    CHECK(contains(menusShown, "<TDATA>Delete;") && contains(menusShown, "selected>") == false && findRoot('E', "TDATA", &file) == 0);
    CHECK(findRoot('E', "CACHE", &file) == 1 && hasSource('E') && isDriveValid(false));

    // Inverted, with the triggers and the white button. A does nothing on a file.
    fillE();
    SELECT("Copy to the other panel", pressButtons(">A<dAdAdAuXKW"));
    CHECK(contains(menusShown, "<2 selected>Copy") && contains(screen, "[sub]") && findRoot('C', "sub", &file) == 0);
    CHECK(isSame('C', "big.bin", 150000) && findRoot('C', "empty", &file) == 1 && hasSource('E') && isDriveValid(false));
    // Everything, from the end of the list
    isDialogRefused = true;
    SELECT("Delete", pressButtons("dAvK^S"));
    CHECK(contains(menusShown, "<4 selected>Delete;") && hasSource('E'));
    isDialogRefused = false;

    // Moved all at once
    fillE();
    SELECT("Move to the other panel", pressButtons("rAldAdAXXXS"));
    CHECK(isSame('C', "\\sub\\small.bin", 5) && isSame('C', "big.bin", 150000) && findRoot('C', "empty", &file) == 1);
    CHECK(isSameE("\\src\\big.bin", 150000) == false && findRoot('E', "src", &file) == 1 && isDriveValid(false));
    // The other panel is in one of the folders that go away
    SELECT("Delete", pressButtons("rdAdAldAXXXXS"));
    CHECK(contains(menusShown, "<4 selected>") && isDriveValid(false));
    CHECK(findRoot('E', "src", &file) == 0 && findRoot('E', "UDATA", &file) == 0);
    pressButtons("XKAX"); // Drives can't be selected

    startTest("File explorer: only draws what changes while copying");
    fillE();
    loopTime = 200;
    SELECT("Move to the other panel", pressButtons("rAldAdS"));
    loopTime = 0;
    CHECK(countOf(screen, "Moving") == 1 && countOf(screen, "to cancel") == 1);
    CHECK(contains(screen, "big.bin") && contains(screen, "small.bin") && countOf(screen, "big.bin") <= 4); // Checked and copied, checked and deleted
    CHECK(hasSource('C') && findRoot('E', "src", &file) == 0 && isDriveValid(false));

    startTest("File explorer: cancelled, and drives that fail");
    fillE();
    SELECT("Copy to the other panel", pressButtons("rAldAdSB"));
    CHECK(contains(screen, "Cancelled") && findRoot('C', "src", &file) == 0);
    for (int writes = 0; writes < 1000; writes++) {
        fillE();
        xbox.writesLeft = writes;
        SELECT("Move to the other panel", pressButtons("rAldAdS"));
        xbox.writesLeft = -1;
        CHECK(isDriveValid(true));
        if (contains(screen, "Unable to") == false) {
            CHECK(writes > 30 && hasSource('C') && findRoot('E', "src", &file) == 0);
            break;
        }
        CHECK(hasSource('E') || hasSource('C')); // At least one of them is whole
    }
    CHECK(xbox.writesLeft == -1 && hasSource('C'));

    fillE();
    clearScreen();
    xbox.diskFails = true;
    pressButtons("d");
    CHECK(contains(screen, "No drive connected"));
    xbox.diskFails      = false;
    driveInfo[0].exists = false;
    pressButtons("ASrA");
}

static bool isFile(FATXPartition* partition, const char* name, uint32_t size) {
    FATXFILEINFO file;
    bool         same;

    if (LoadFATXFile(partition, name, &file) == false) {
        return false;
    }
    same = file.fileSize == size && memcmp(file.buffer, data, size) == 0;
    free(file.buffer);
    return same;
}

static void testNewFiles(void) {
    static const uint32_t sizes[] = {0, 1, 16383, 16384, 16385, 150000};
    FATXPartition*        partition;
    FATXNewFile           files[2];
    DirEntry              entry;
    uint32_t              written;

    startTest("FATX: files written piece by piece, two at once");
    resetXbox(NO_MODCHIP, false);
    formatDisk();
    fillData(4);
    partition = FATXOpenDrive(0, 'E');
    for (int i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        CHECK(FATXStartFile(partition, FATX_ROOT_FAT_CLUSTER, "a.bin", &files[0])); // Replaces the last one
        CHECK(FATXStartFile(partition, FATX_ROOT_FAT_CLUSTER, "b.bin", &files[1]));
        for (written = 0; written < sizes[i];) {
            const uint32_t length = sizes[i] - written < 5000 ? sizes[i] - written : 5000;

            CHECK(FATXAppend(&files[0], &data[written], length) && FATXAppend(&files[1], &data[written], length));
            written += length;
        }
        CHECK(FATXFinishFile(&files[0]));
        CHECK(FATXWriteFile(partition, FATX_ROOT_FAT_CLUSTER, "c.bin", data, 40000)); // Before the other one is finished
        CHECK(FATXFinishFile(&files[1]));
        CHECK(isFile(partition, "a.bin", sizes[i]) && isFile(partition, "b.bin", sizes[i]) && isFile(partition, "c.bin", 40000));
        CHECK(isDriveValid(false));
    }

    // Cancelled: the old one stays
    CHECK(FATXStartFile(partition, FATX_ROOT_FAT_CLUSTER, "a.bin", &files[0]) && FATXAppend(&files[0], &data[1], 100000));
    FATXCancelFile(&files[0]);
    CHECK(isFile(partition, "a.bin", 150000) && isDriveValid(false));

    CHECK(FATXStartFile(partition, FATX_ROOT_FAT_CLUSTER, "a?.bin", &files[0]) == false);
    CHECK(FATXMakeDir(partition, FATX_ROOT_FAT_CLUSTER, "folder") != -1);
    CHECK(FATXStartFile(partition, FATX_ROOT_FAT_CLUSTER, "folder", &files[0]) && FATXFinishFile(&files[0]) == false);
    CHECK(FATXFind(partition, FATX_ROOT_FAT_CLUSTER, "folder", &entry) == 1 && entry.isDirectory && isDriveValid(false));
    CloseFATXPartition(partition);

    // Until the drive is full
    driveInfo[0].sectorCount = SECTOR_EXTEND + 4000;
    FATXFormatExtendedDrive(0, 5, SECTOR_EXTEND, 2000);
    partition = FATXOpenDrive(0, 'F');
    CHECK(partition != NULL && FATXWriteFile(partition, FATX_ROOT_FAT_CLUSTER, "a.bin", data, 100000));
    CHECK(FATXStartFile(partition, FATX_ROOT_FAT_CLUSTER, "b.bin", &files[0]));
    for (written = 0; written < 2000 * 512 && FATXAppend(&files[0], data, 10000); written += 10000)
        ;
    CHECK(written > 500000 && written < 2000 * 512);
    FATXCancelFile(&files[0]);
    CHECK(isFile(partition, "a.bin", 100000) && FATXWriteFile(partition, FATX_ROOT_FAT_CLUSTER, "b.bin", data, 200000)); // It's free again
    CloseFATXPartition(partition);
}

static void testContinuedFiles(void) {
    static const uint32_t sizes[] = {0, 1, 511, 512, 513, 16383, 16384, 16385, 32768, 50000};
    static const uint32_t added[] = {0, 1, 511, 16383, 16384, 60000};
    FATXPartition*        partition;
    FATXNewFile           files[2];
    DirEntry              entry;

    startTest("FATX: files continued at their end");
    resetXbox(NO_MODCHIP, false);
    formatDisk();
    fillData(4);
    partition = FATXOpenDrive(0, 'E');
    for (int i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        for (int j = 0; j < sizeof(added) / sizeof(added[0]); j++) {
            CHECK(FATXStartFile(partition, FATX_ROOT_FAT_CLUSTER, "a.bin", &files[0]) && FATXAppend(&files[0], data, sizes[i]) && FATXFinishFile(&files[0]));
            CHECK(FATXWriteFile(partition, FATX_ROOT_FAT_CLUSTER, "b.bin", data, 20000)); // Right after it
            for (int k = 0; k < 2; k++) {
                CHECK(FATXFind(partition, FATX_ROOT_FAT_CLUSTER, k == 0 ? "a.bin" : "b.bin", &entry) == 1);
                CHECK(FATXContinueFile(partition, FATX_ROOT_FAT_CLUSTER, &entry, &files[k]));
            }
            for (uint32_t written = 0; written < added[j]; written += 5000) {
                const uint32_t length = added[j] - written < 5000 ? added[j] - written : 5000;

                CHECK(FATXAppend(&files[0], &data[sizes[i] + written], length) && FATXAppend(&files[1], &data[20000 + written], length));
            }
            CHECK(isFile(partition, "a.bin", sizes[i]) && isFile(partition, "b.bin", 20000)); // Not yet
            CHECK(FATXFinishFile(&files[0]) && isFile(partition, "a.bin", sizes[i] + added[j]) && isFile(partition, "b.bin", 20000));
            CHECK(FATXFinishFile(&files[1]) && isFile(partition, "b.bin", 20000 + added[j]) && isDriveValid(false));
        }
    }

    // Cancelled, and what can't be continued
    CHECK(FATXWriteFile(partition, FATX_ROOT_FAT_CLUSTER, "a.bin", data, 20000) && FATXFind(partition, FATX_ROOT_FAT_CLUSTER, "a.bin", &entry) == 1);
    CHECK(FATXContinueFile(partition, FATX_ROOT_FAT_CLUSTER, &entry, &files[0]) && FATXAppend(&files[0], data, 100000));
    FATXCancelFile(&files[0]);
    CHECK(isFile(partition, "a.bin", 20000) && isDriveValid(false));
    CHECK(FATXContinueFile(partition, FATX_ROOT_FAT_CLUSTER, &entry, &files[0]) && FATXAppend(&files[0], data, 100000));
    CHECK(FATXWriteFile(partition, FATX_ROOT_FAT_CLUSTER, "a.bin", data, 30000) && FATXFinishFile(&files[0]) == false); // Another one now
    CHECK(isFile(partition, "a.bin", 30000) && isDriveValid(false));
    CHECK(FATXFind(partition, FATX_ROOT_FAT_CLUSTER, "a.bin", &entry) == 1);
    entry.size = 100000; // More than its clusters
    CHECK(FATXContinueFile(partition, FATX_ROOT_FAT_CLUSTER, &entry, &files[0]) == false);
    CHECK(FATXFind(partition, FATX_ROOT_FAT_CLUSTER, "UDATA", &entry) == 1 && FATXContinueFile(partition, FATX_ROOT_FAT_CLUSTER, &entry, &files[0]) == false);
    CHECK(isDriveValid(false));
    CloseFATXPartition(partition);
}

// Power cuts leave everything in between on the disk
static void testContinuedFailures(void) {
    static const uint32_t sizes[]    = {20000, 32768};
    int                   longChains = 0;

    startTest("FATX: write errors while a file is continued");
    for (int i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        bool isWritten = false;

        for (int writes = 0; writes < 100 && isWritten == false; writes++) {
            FATXPartition* partition;
            FATXNewFile    file;
            DirEntry       entry;
            bool           hadLongChain;

            resetXbox(NO_MODCHIP, false);
            formatDisk();
            fillData(3);
            CHECK(writeE(FATX_ROOT_FAT_CLUSTER, "a.bin", sizes[i]) && writeE(FATX_ROOT_FAT_CLUSTER, "b.bin", 30000));
            partition = FATXOpenDrive(0, 'E');
            CHECK(FATXFind(partition, FATX_ROOT_FAT_CLUSTER, "a.bin", &entry) == 1 && FATXContinueFile(partition, FATX_ROOT_FAT_CLUSTER, &entry, &file));
            xbox.writesLeft = writes;
            if (FATXAppend(&file, &data[sizes[i]], 70000)) {
                isWritten = FATXFinishFile(&file);
            } else {
                FATXCancelFile(&file);
            }
            isWritten = isWritten && xbox.writesLeft > 0;
            CloseFATXPartition(partition); // The drive is off from now on
            xbox.writesLeft = -1;
            CHECK(isDriveValid(true) && isSameE("b.bin", 30000));
            CHECK(isSameE("a.bin", sizes[i] + 70000) || (isWritten == false && isSameE("a.bin", sizes[i])));
            hadLongChain = hasLongChain;
            longChains += hadLongChain;

            // It can be continued after that, and nothing more is lost
            partition = FATXOpenDrive(0, 'E');
            CHECK(FATXFind(partition, FATX_ROOT_FAT_CLUSTER, "a.bin", &entry) == 1 && FATXContinueFile(partition, FATX_ROOT_FAT_CLUSTER, &entry, &file));
            CHECK(FATXAppend(&file, &data[entry.size], 150000 - entry.size) && FATXFinishFile(&file) && isFile(partition, "a.bin", 150000));
            CloseFATXPartition(partition);
            CHECK(isDriveValid(hadLongChain == false) && hasLongChain == false && isSameE("b.bin", 30000));
        }
        CHECK(isWritten);
    }
    CHECK(longChains > 0); // This was tested too
}

static void testNewFileFailures(void) {
    bool isWritten = false;

    startTest("FATX: write errors while replacing a file piece by piece");
    for (int writes = 0; writes < 1000 && isWritten == false; writes++) {
        FATXPartition* partition;
        FATXNewFile    file;

        resetXbox(NO_MODCHIP, false);
        formatDisk();
        fillData(1);
        CHECK(writeE(FATX_ROOT_FAT_CLUSTER, "a.bin", 50000));
        partition       = FATXOpenDrive(0, 'E');
        xbox.writesLeft = writes;
        CHECK(FATXStartFile(partition, FATX_ROOT_FAT_CLUSTER, "a.bin", &file));
        fillData(2);
        if (FATXAppend(&file, data, 70000)) {
            isWritten = FATXFinishFile(&file);
        } else {
            FATXCancelFile(&file);
        }
        isWritten       = isWritten && xbox.writesLeft > 0;
        xbox.writesLeft = -1;
        CloseFATXPartition(partition);
        CHECK(isDriveValid(true));
        if (isSameE("a.bin", 70000) == false) {
            CHECK(isWritten == false);
            fillData(1);
            CHECK(isSameE("a.bin", 50000));
        }
    }
    CHECK(isWritten);
}

// 128 clusters of E: have their chain map entries in one sector
#define LONG_FILE (300 * 16384)

static bool writeLongFile(FATXPartition* partition, const char* name) {
    FATXNewFile file;

    CHECK(FATXStartFile(partition, FATX_ROOT_FAT_CLUSTER, name, &file));
    for (uint32_t written = 0; written < LONG_FILE; written += 16384) {
        if (FATXAppend(&file, data, 16384) == false) {
            FATXCancelFile(&file);
            return false;
        }
    }
    return FATXFinishFile(&file);
}

static void testLongChains(void) {
    FATXPartition* partition;
    DirEntry       file;
    uint32_t       count;
    bool           isDeleted = false;

    startTest("FATX: long files don't need many commands");
    resetXbox(NO_MODCHIP, false);
    formatDisk();
    fillData(7);
    partition = FATXOpenDrive(0, 'E');
    CHECK(partition->clusterSize == 16384 && partition->chainMapEntrySize == 4);
    count = xbox.writeCount;
    CHECK(writeLongFile(partition, "long.bin"));
    CHECK(xbox.writeCount - count <= 300 + 10); // One for each cluster, and a few for the chain map and the folder
    CHECK(FATXFind(partition, FATX_ROOT_FAT_CLUSTER, "long.bin", &file) == 1 && file.size == LONG_FILE);
    count = xbox.writeCount;
    CHECK(FATXDelete(partition, FATX_ROOT_FAT_CLUSTER, &file));
    CHECK(xbox.writeCount - count <= 6);
    CloseFATXPartition(partition);
    CHECK(isDriveValid(false));

    startTest("FATX: a drive that stops while a long file is deleted");
    for (int writes = 0; writes < 20 && isDeleted == false; writes++) {
        resetXbox(NO_MODCHIP, false);
        formatDisk();
        partition = FATXOpenDrive(0, 'E');
        CHECK(writeLongFile(partition, "long.bin") && FATXWriteFile(partition, FATX_ROOT_FAT_CLUSTER, "other.bin", data, 50000));
        CHECK(FATXFind(partition, FATX_ROOT_FAT_CLUSTER, "long.bin", &file) == 1);
        xbox.writesLeft = writes;
        CHECK(FATXDelete(partition, FATX_ROOT_FAT_CLUSTER, &file) == (writes > 0));
        isDeleted       = xbox.writesLeft > 0;
        xbox.writesLeft = -1;
        CloseFATXPartition(partition);
        CHECK(isDriveValid(isDeleted == false) && isSameE("other.bin", 50000));
        CHECK(findRoot('E', "long.bin", &file) == (writes == 0));
    }
    CHECK(isDeleted);

    // It works again before the drive is closed: nothing is lost, and the other file that was being written is whole
    startTest("FATX: a drive that fails for a moment");
    for (int writes = 0; writes < 12; writes++) {
        FATXNewFile first;

        resetXbox(NO_MODCHIP, false);
        formatDisk();
        partition = FATXOpenDrive(0, 'E');
        CHECK(FATXStartFile(partition, FATX_ROOT_FAT_CLUSTER, "first.bin", &first) && FATXAppend(&first, data, 40000));
        xbox.writesLeft = writes;
        FATXWriteFile(partition, FATX_ROOT_FAT_CLUSTER, "second.bin", data, 60000);
        xbox.writesLeft = -1;
        CHECK(FATXAppend(&first, &data[40000], 30000) && FATXFinishFile(&first));
        CloseFATXPartition(partition);
        CHECK(isDriveValid(true) && isSameE("first.bin", 70000));
        CHECK(findRoot('E', "second.bin", &file) == 0 || isSameE("second.bin", 60000));
    }
}

static void testSeek(void) {
    static const uint32_t offsets[] = {0, 512, 16384, 16896, 32768, 99840, 100000};
    FATXPartition*        partition;
    DirEntry              file;

    startTest("FATX: reading from the middle of a file");
    resetXbox(NO_MODCHIP, false);
    formatDisk();
    fillData(5);
    CHECK(writeE(FATX_ROOT_FAT_CLUSTER, "a.bin", 100000));
    partition = FATXOpenDrive(0, 'E');
    CHECK(FATXFind(partition, FATX_ROOT_FAT_CLUSTER, "a.bin", &file) == 1);
    for (int i = 0; i < sizeof(offsets) / sizeof(offsets[0]); i++) {
        FilePosition   position;
        const uint32_t length = 100000 - offsets[i];

        CHECK(FATXSeek(partition, &file, &position, offsets[i]) && FATXReadNext(partition, &file, &position, loaded, length));
        CHECK(memcmp(loaded, &data[offsets[i]], length) == 0);
    }
    {
        FilePosition position;

        CHECK(FATXSeek(partition, &file, &position, 100001) == false);
    }
    CloseFATXPartition(partition);
}

static void testMove(void) {
    FATXPartition* partition;
    DirEntry       file, folder, moved;
    char           name[30];
    bool           isMoved = false;

    startTest("FATX: files and folders moved to another folder");
    resetXbox(NO_MODCHIP, false);
    formatDisk();
    fillData(8);
    partition = FATXOpenDrive(0, 'E');
    CHECK(FATXWriteFile(partition, FATX_ROOT_FAT_CLUSTER, "a.bin", data, 50000) && FATXMakeDir(partition, FATX_ROOT_FAT_CLUSTER, "full") != -1);
    CHECK(FATXFind(partition, FATX_ROOT_FAT_CLUSTER, "a.bin", &file) == 1 && FATXFind(partition, FATX_ROOT_FAT_CLUSTER, "full", &folder) == 1);
    for (int i = 0; i < 16384 / FATX_DIRECTORYENTRY_SIZE; i++) { // The folder needs another cluster for the next one
        sprintf(name, "%d", i);
        CHECK(FATXWriteFile(partition, folder.start, name, data, 1));
    }
    CHECK(FATXSetDate(partition, FATX_ROOT_FAT_CLUSTER, &file, 0x1234, 0x5678));
    CHECK(FATXMove(partition, FATX_ROOT_FAT_CLUSTER, &file, folder.start, "5") == false && FATXMove(partition, FATX_ROOT_FAT_CLUSTER, &file, folder.start, "a/b") == false);
    CHECK(FATXMove(partition, FATX_ROOT_FAT_CLUSTER, &file, folder.start, "b.bin"));
    CHECK(FATXFind(partition, FATX_ROOT_FAT_CLUSTER, "a.bin", &moved) == 0 && isFile(partition, "full/b.bin", 50000));
    CHECK(FATXFind(partition, folder.start, "b.bin", &moved) == 1 && moved.start == file.start && moved.date == 0x1234 && moved.time == 0x5678);
    CHECK(FATXMove(partition, FATX_ROOT_FAT_CLUSTER, &file, folder.start, "c.bin") == false); // It's not there anymore
    CHECK(FATXMove(partition, folder.start, &moved, folder.start, "c.bin") && isFile(partition, "full/c.bin", 50000));
    CHECK(FATXMove(partition, FATX_ROOT_FAT_CLUSTER, &folder, folder.start, "itself") == false);
    CHECK(FATXFind(partition, FATX_ROOT_FAT_CLUSTER, "UDATA", &file) == 1 && FATXMove(partition, FATX_ROOT_FAT_CLUSTER, &folder, file.start, "saves"));
    CHECK(isFile(partition, "UDATA/saves/c.bin", 50000));
    CloseFATXPartition(partition);
    CHECK(isDriveValid(false));

    // The drive stops for good, or works again after one error
    startTest("FATX: a drive that fails while a file is moved");
    for (int writes = 0; writes < 20 && isMoved == false; writes++) {
        bool isOld, isNew;

        resetXbox(NO_MODCHIP, false);
        formatDisk();
        partition = FATXOpenDrive(0, 'E');
        CHECK(FATXWriteFile(partition, FATX_ROOT_FAT_CLUSTER, "a.bin", data, 50000) && FATXFind(partition, FATX_ROOT_FAT_CLUSTER, "UDATA", &folder) == 1);
        CHECK(FATXFind(partition, FATX_ROOT_FAT_CLUSTER, "a.bin", &file) == 1);
        xbox.writesLeft = writes;
        isMoved         = FATXMove(partition, FATX_ROOT_FAT_CLUSTER, &file, folder.start, "b.bin");
        xbox.writesLeft = -1;
        isOld           = isFile(partition, "a.bin", 50000);
        isNew           = isFile(partition, "UDATA/b.bin", 50000);
        CHECK(isOld || isNew); // Never lost
        CHECK(isMoved == (isOld == false));
        CloseFATXPartition(partition);
    }
    CHECK(isMoved && isDriveValid(false));
}

static void testRename(void) {
    FATXPartition* partition;
    DirEntry       file;

    startTest("FATX: renamed files and folders");
    resetXbox(NO_MODCHIP, false);
    formatDisk();
    fillData(6);
    CHECK(writeE(FATX_ROOT_FAT_CLUSTER, "a.bin", 1000) && writeE(FATX_ROOT_FAT_CLUSTER, "b.bin", 2000));
    partition = FATXOpenDrive(0, 'E');
    CHECK(FATXFind(partition, FATX_ROOT_FAT_CLUSTER, "a.bin", &file) == 1);
    CHECK(FATXRename(partition, FATX_ROOT_FAT_CLUSTER, &file, "B.bin") == false); // Another one
    CHECK(FATXRename(partition, FATX_ROOT_FAT_CLUSTER, &file, "a*.bin") == false);
    CHECK(FATXRename(partition, FATX_ROOT_FAT_CLUSTER, &file, "") == false);
    CHECK(FATXRename(partition, FATX_ROOT_FAT_CLUSTER, &file, "A.BIN"));
    CHECK(FATXFind(partition, FATX_ROOT_FAT_CLUSTER, "a.bin", &file) == 1 && strcmp(file.name, "A.BIN") == 0);
    CHECK(FATXRename(partition, FATX_ROOT_FAT_CLUSTER, &file, "a name with exactly forty-two characters.."));
    CHECK(FATXRename(partition, FATX_ROOT_FAT_CLUSTER, &file, "c.bin") == false); // It's not there anymore
    CHECK(isFile(partition, "a name with exactly forty-two characters..", 1000) && isFile(partition, "b.bin", 2000));

    CHECK(FATXFind(partition, FATX_ROOT_FAT_CLUSTER, "UDATA", &file) == 1 && file.isDirectory);
    CHECK(FATXWriteFile(partition, file.start, "in.bin", data, 100) && FATXRename(partition, FATX_ROOT_FAT_CLUSTER, &file, "saves"));
    CHECK(isFile(partition, "saves/in.bin", 100) && isDriveValid(false));
    CloseFATXPartition(partition);
}

#define BIG_FILE_SIZE (160 * 1024 * 1024)

// Whoever sent the file waits for the end, so that must not need many disk commands
static void testFinishSpeed(void) {
    static const uint32_t sizes[] = {1000, 1000, BIG_FILE_SIZE, BIG_FILE_SIZE, 1000};
    uint32_t              commands, flushes;
    FATXNewFile           newFile;
    FATXPartition*        partition;

    startTest("FATX: disk commands at the end of a file");
    resetXbox(NO_MODCHIP, false);
    formatDisk();
    partition = FATXOpenDrive(0, 'E');
    for (int i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) { // New, replaced, then the same with a big one
        const bool isReplaced = i == 1 || i >= 3;

        CHECK(FATXStartFile(partition, FATX_ROOT_FAT_CLUSTER, i < 2 ? "small.bin" : "big.bin", &newFile));
        flushes = xbox.flushCount;
        for (uint32_t left = sizes[i]; left > 0; left -= left < 163840 ? left : 163840) {
            CHECK(FATXAppend(&newFile, data, left < 163840 ? left : 163840));
        }
        CHECK(xbox.flushCount - flushes == sizes[i] / (16 * 1024 * 1024));

        commands = xbox.readCount + xbox.writeCount;
        flushes  = xbox.flushCount;
        CHECK(FATXFinishFile(&newFile));
        CHECK(xbox.readCount + xbox.writeCount - commands <= 10 && xbox.flushCount - flushes == (isReplaced ? 3 : 2));
    }
    CloseFATXPartition(partition);
    CHECK(isDriveValid(false));
}

// Only the clusters in that sector are lost
static void testBadChainMapSector(void) {
    FATXPartition* partition;
    FATXNewFile    newFile;
    DirEntry       file;
    FilePosition   position;

    startTest("FATX: bad sector in the chain map");
    resetXbox(NO_MODCHIP, false);
    formatDisk();
    fillData(5);
    partition = FATXOpenDrive(0, 'E');
    CHECK(FATXStartFile(partition, FATX_ROOT_FAT_CLUSTER, "big.bin", &newFile));
    for (int i = 0; i < 4 * 128 * 16384 / 65536; i++) { // 4 sectors of the chain map
        CHECK(FATXAppend(&newFile, data, 65536));
    }
    CHECK(FATXFinishFile(&newFile) && FATXFind(partition, FATX_ROOT_FAT_CLUSTER, "big.bin", &file) == 1);
    CloseFATXPartition(partition);

    partition      = FATXOpenDrive(0, 'E');
    xbox.badSector = partition->partitionStart + FATX_PARTITION_HEADERSIZE / 512 + 3;
    CHECK(FATXSeek(partition, &file, &position, 2 * 128 * 16384) && FATXSeek(partition, &file, &position, file.size) == false);
    xbox.badSector = 0;
    CHECK(FATXSeek(partition, &file, &position, file.size));
    CloseFATXPartition(partition);
}

// Everything that can be done with a file or folder
static void useEntry(FATXPartition* partition, const DirEntry* entry) {
    DirEntry     inner[10];
    FATXFILEINFO file;
    FilePosition position = {0};
    char         name[DIRENTRY_NAME_MAX + 1];

    CHECK(strlen(entry->name) <= DIRENTRY_NAME_MAX);
    strcpy(name, entry->name);
    if (entry->isDirectory) {
        if (FATXReadDir(partition, entry->start, inner, 10) > 0) {
            FATXDelete(partition, entry->start, &inner[0]);
        }
        if (pickRandom(4) == 0) {
            FATXWriteFile(partition, entry->start, "new.bin", data, 20000);
        }
    } else {
        if (LoadFATXFile(partition, name, &file)) {
            free(file.buffer);
        }
        if (entry->size <= sizeof(loaded)) {
            FATXReadNext(partition, entry, &position, loaded, entry->size);
        }
    }
    if (pickRandom(4) == 0) {
        FATXDelete(partition, FATX_ROOT_FAT_CLUSTER, entry);
    } else if (pickRandom(4) == 0) {
        FATXRename(partition, FATX_ROOT_FAT_CLUSTER, entry, "renamed.bin");
    }
}

static void testDamagedDrives(void) {
    static uint8_t header[2 * 4096]; // With the start of the chain map
    static uint8_t clusters[12][16384];
    FATXPartition* partition;
    DirEntry       entries[20];
    uint64_t       clusterStart;
    int            folder;

    startTest("FATX: damaged drives");
    resetXbox(NO_MODCHIP, false);
    formatDisk();
    fillData(1);
    CHECK(writeE(FATX_ROOT_FAT_CLUSTER, "small.bin", 100) && writeE(FATX_ROOT_FAT_CLUSTER, "a long name of forty-two characters 1234.x", 40000));
    partition = FATXOpenDrive(0, 'E');
    folder    = FATXMakeDir(partition, FATX_ROOT_FAT_CLUSTER, "folder");
    CHECK(FATXWriteFile(partition, folder, "inside.bin", data, 20000));
    clusterStart = partition->partitionStart * 512 + partition->cluster1Address;
    CloseFATXPartition(partition);
    CHECK(hostReadDisk(E_START, header, sizeof(header)) && hostReadDisk(clusterStart, clusters, sizeof(clusters)));

    for (int i = 0; i < 1500; i++) {
        int count;

        startRandom(i);
        CHECK(hostWriteDisk(E_START, header, sizeof(header)) && hostWriteDisk(clusterStart, clusters, sizeof(clusters)));
        for (int left = 1 + pickRandom(4); left > 0; left--) {
            const uint32_t value    = pickRandomValue();
            const uint32_t size     = 1 << pickRandom(3);
            uint64_t       position = clusterStart + pickRandom(12) * 16384 + pickRandom(8) * FATX_DIRECTORYENTRY_SIZE + pickRandom(FATX_DIRECTORYENTRY_SIZE);

            if (pickRandom(6) == 0) {
                position = E_START + pickRandom(24);
            } else if (pickRandom(3) == 0) {
                position = E_START + 4096 + pickRandom(20) * 4;
            }
            CHECK(hostWriteDisk(position, &value, size));
        }

        partition = FATXOpenDrive(0, 'E');
        if (partition == NULL) {
            continue;
        }
        count = FATXReadDir(partition, FATX_ROOT_FAT_CLUSTER, entries, 20);
        for (int j = 0; j < count; j++) {
            useEntry(partition, &entries[j]);
        }
        FATXWriteFile(partition, FATX_ROOT_FAT_CLUSTER, "new.bin", data, 5000 + pickRandom(60000));
        FATXMakeDir(partition, FATX_ROOT_FAT_CLUSTER, "new");
        CloseFATXPartition(partition);
    }
}

void testFatx(void) {
    testFormat();
    testFormatCache();
    testFreeSpace();
    testFormatExtended();
    testChainMapSizes();
    testTableCopies();
    testFormatMenu();
    testFormatExisting();
    testFindTable();
    testWriteTable();
    testFormatFailures();
    testFileSizes();
    testFolders();
    testPaths();
    testFailures();
    testDelete();
    testExplorer();
    testNewFiles();
    testNewFileFailures();
    testContinuedFiles();
    testContinuedFailures();
    testLongChains();
    testSeek();
    testRename();
    testMove();
    testFinishSpeed();
    testBadChainMapSector();
    testDamagedDrives();
}
