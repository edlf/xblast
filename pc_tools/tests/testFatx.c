#include "BootFATX.h"
#include "BootIde.h"
#include "HDDMenuActions.h"
#include "fakes.h"
#include "host.h"
#include "string.h"
#include "tests.h"
#include <stdlib.h>

#define E_START ((uint64_t)SECTOR_STORE * 512)
#define E_SIZE  ((uint64_t)SECTORS_STORE * 512)

static unsigned char data[200000];
static unsigned char loaded[200000];

// The checks below read the drive on their own. Reading back with the tested code could hide a mistake made both ways.

static uint32_t      clusterSize, clusterCount;
static uint64_t      firstCluster;
static unsigned char used[0x200000 / 8];
static unsigned int  usedCount;
static bool          isDamaged;

static uint32_t      nextCluster(uint32_t cluster) {
    uint32_t next = 0;

    hostReadDisk(E_START + FATX_PARTITION_HEADERSIZE + (uint64_t)cluster * 4, &next, 4);
    return next;
}

// Returns how many clusters are in the chain
static unsigned int checkChain(uint32_t cluster) {
    unsigned int count = 0;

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
            } else if (entry.FileSize != 0 && checkChain(entry.FirstCluster) != (entry.FileSize + clusterSize - 1) / clusterSize) {
                isDamaged = true;
            }
        }
    }
}

// No damage on E:. Clusters marked as used that aren't part of a file or folder are lost space.
static bool isDriveValid(bool allowLostSpace) {
    static uint32_t chainMap[1024];
    PARTITIONHEADER header;
    unsigned int    marked = 0;

    hostReadDisk(E_START, &header, sizeof(header));
    clusterSize  = header.clusterSize * 512;
    clusterCount = E_SIZE / clusterSize;
    firstCluster = E_START + FATX_PARTITION_HEADERSIZE + ((clusterCount * 4 + 4095) & ~4095);
    usedCount    = 0;
    isDamaged    = header.magic != FATX_PARTITION_MAGIC;
    memset(used, 0, sizeof(used));
    if (isDamaged == false) {
        checkFolder(FATX_ROOT_FAT_CLUSTER);
    }

    // The files of these tests are all at the start
    hostReadDisk(E_START + FATX_PARTITION_HEADERSIZE, chainMap, sizeof(chainMap));
    for (int i = 1; i < 1024; i++) {
        marked += chainMap[i] != 0;
    }
    return isDamaged == false && (allowLostSpace ? marked >= usedCount : marked == usedCount);
}

static bool writeE(int folder, char *name, uint32_t size) {
    FATXPartition *partition = FATXOpenDrive(0, 'E');
    const bool     written   = FATXWriteFile(partition, folder, name, data, size);

    CloseFATXPartition(partition);
    return written;
}

static bool isSameE(char *name, uint32_t size) {
    FATXPartition *partition = FATXOpenDrive(0, 'E');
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

static void fillData(unsigned char seed) {
    for (int i = 0; i < sizeof(data); i++) {
        data[i] = seed + i * 7 + (i >> 8);
    }
}

static void testFormat(void) {
    DirEntry       entries[4];
    FATXPartition *partition;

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
static void checkNewPartition(FATXPartition *partition, const char volumeID) {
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

static void testFormatExtended(void) {
    // In sectors. FATX16, FATX32, and one with bigger clusters
    static const uint64_t sizes[] = {1000000, 16777216, 0x20000001};

    startTest("FATX: formatted F: and G:, and the partition table");
    for (int i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        const uint64_t     startG = SECTOR_EXTEND + sizes[i];
        unsigned char      sector[512];
        XboxPartitionTable table;

        resetXbox(NO_MODCHIP, false);
        fillData(i);
        tsaHarddiskInfo[0].m_dwCountSectorsTotal = startG + sizes[0];
        FATXFormatExtendedDrive(0, 5, SECTOR_EXTEND, sizes[i]);
        CHECK(FATXOpenDrive(0, 'G') == NULL);
        FATXFormatExtendedDrive(0, 6, startG, sizes[0]); // Keeps F:
        checkNewPartition(FATXOpenDrive(0, 'F'), 'F');
        checkNewPartition(FATXOpenDrive(0, 'G'), 'G');

        CHECK(sizeof(table) == sizeof(sector)); // It's written as a whole sector
        hostReadDisk(0, &table, sizeof(table));
        CHECK(FATXCheckMBR(0) && tsaHarddiskInfo[0].m_fHasPartitionTable == 1);
        CHECK(table.TableEntries[5].LBAStart == SECTOR_EXTEND && table.TableEntries[5].LBASize == sizes[i]);
        CHECK(table.TableEntries[6].LBAStart == startG && table.TableEntries[6].LBASize == sizes[0]);
    }

    resetXbox(NO_MODCHIP, false);
    FATXFormatExtendedDrive(0, XboxPartitionTableEntryCount, SECTOR_EXTEND, 1000000);
    CHECK(contains(screen, "out of bounds") && contains(screen, "[ ok ]") == false);
    CHECK(tsaHarddiskInfo[0].m_fHasPartitionTable == 0);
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
        FATXPartition *partition;
        unsigned char  root;

        resetXbox(NO_MODCHIP, false);
        fillData(i);
        tsaHarddiskInfo[0].m_dwCountSectorsTotal = SECTOR_EXTEND + drives[i].size + SECTORS_PER_4KB;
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
    tsaHarddiskInfo[0].m_dwCountSectorsTotal = SECTOR_EXTEND + 1000;
    FATXFormatExtendedDrive(0, 5, SECTOR_EXTEND, 64);
    CHECK(contains(screen, "too small") && tsaHarddiskInfo[0].m_fHasPartitionTable == 0);
}

static bool readTable(uint64_t sector, XboxPartitionTable *table) {
    hostReadDisk(sector * 512, table, sizeof(*table));
    return memcmp(table->Magic, LBA48_Partition_Table_Magic, LBA48_Partition_Table_Magic_Size) == 0;
}

static bool isSameButVersion(const XboxPartitionTable *a, const XboxPartitionTable *b) {
    return memcmp(a->TableEntries, b->TableEntries, sizeof(a->TableEntries)) == 0;
}

// BIOSes with the Titan patch only use the copy at the end of the drive
static void testTableCopies(void) {
    static const struct {
        uint32_t     extraSectors; // After SECTOR_EXTEND
        unsigned int physicalSize;
        uint32_t     tableSector; // Also after SECTOR_EXTEND
    } drives[] = {
        {4000000,  512, 3999999},
        {4000003,  512, 4000002},
        {4000000, 4096, 3999992}, // The first sector of the last 4KB block
        {4000003, 4096, 3999992},
    };
    static const unsigned char zeros[512];
    XboxPartitionTable         start, end;

    startTest("FATX: both copies of the partition table");
    for (int i = 0; i < sizeof(drives) / sizeof(drives[0]); i++) {
        const uint64_t tableSector = SECTOR_EXTEND + drives[i].tableSector;
        uint64_t       usableEnd;

        resetXbox(NO_MODCHIP, false);
        fillData(i);
        tsaHarddiskInfo[0].m_dwCountSectorsTotal  = SECTOR_EXTEND + drives[i].extraSectors;
        tsaHarddiskInfo[0].m_dwPhysicalSectorSize = drives[i].physicalSize;
        usableEnd                                 = FATXGetUsableEnd(0);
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
    tsaHarddiskInfo[0].m_dwCountSectorsTotal = SECTOR_EXTEND + 4000000;
    FATXFormatExtendedDrive(0, 5, SECTOR_EXTEND, 4000000);
    CHECK(readTable(0, &start) && readTable(SECTOR_EXTEND + 3999999, &end) == false);
    checkNewPartition(FATXOpenDrive(0, 'F'), 'F');

    // Only the standard partitions: the last sector is a part of E:
    resetXbox(NO_MODCHIP, false);
    FATXSetInitMBR(0);
    CHECK(readTable(0, &start) && readTable(SECTOR_EXTEND - 1, &end) == false);

    // Sector 0 isn't changed if the other copy can't be written
    resetXbox(NO_MODCHIP, false);
    tsaHarddiskInfo[0].m_dwCountSectorsTotal = SECTOR_EXTEND + 4000000;
    xbox.writesLeft                          = 0;
    FATXSetInitMBR(0);
    CHECK(contains(screen, "[ !! ]") && tsaHarddiskInfo[0].m_fHasPartitionTable == 0);
    xbox.writesLeft = -1;
    CHECK(readTable(0, &start) == false);

    // More than 32 bits
    resetXbox(NO_MODCHIP, false);
    tsaHarddiskInfo[0].m_dwCountSectorsTotal = 0x180000000ULL;
    FATXFormatExtendedDrive(0, 5, SECTOR_EXTEND, FATXGetUsableEnd(0) - SECTOR_EXTEND);
    CHECK(readTable(0, &start) && start.Version == TABLE_VERSION_48BIT);
    CHECK(readTable(0x17fffffffULL, &end) && end.Version == TABLE_VERSION_TITAN && isSameButVersion(&start, &end));
}

// Everything in "Large HDD format"
static void testFormatMenu(void) {
    static const unsigned char options[]       = {F_NOG, F_GEQUAL, F137_G};
    static const uint64_t      totals[]        = {490234752, 976773168, 0x180000003ULL};
    static const unsigned int  physicalSizes[] = {512, 4096};

    startTest("FATX: F: and G: from the menu leave room for the partition table");
    for (int i = 0; i < 3 * 3 * 2; i++) {
        unsigned char                  option = options[i % 3]; // For drive 0
        const uint64_t                 total  = totals[i / 3 % 3];
        XboxPartitionTable             start, end;
        const XboxPartitionTableEntry *f = &start.TableEntries[5], *g = &start.TableEntries[6];
        uint64_t                       endF, endG;

        resetXbox(NO_MODCHIP, false);
        fillData(i);
        tsaHarddiskInfo[0].m_dwCountSectorsTotal  = total;
        tsaHarddiskInfo[0].m_dwPhysicalSectorSize = physicalSizes[i / 9];
        FormatDriveFG(&option);

        CHECK(contains(screen, "[ !! ]") == false);
        CHECK(readTable(0, &start) && readTable(physicalSizes[i / 9] == 512 ? total - 1 : (total & ~7ULL) - 8, &end));
        CHECK(isSameButVersion(&start, &end));
        endF = (((uint64_t)f->LBAStart_high << 32) | f->LBAStart) + (((uint64_t)f->LBASize_high << 32) | f->LBASize);
        endG = (((uint64_t)g->LBAStart_high << 32) | g->LBAStart) + (((uint64_t)g->LBASize_high << 32) | g->LBASize);
        CHECK(f->LBAStart == SECTOR_EXTEND && (option == F_NOG ? endF : endG) == FATXGetUsableEnd(0));
        checkNewPartition(FATXOpenDrive(0, 'F'), 'F');
        if (option == F_NOG) {
            CHECK(g->Flags == 0 && FATXOpenDrive(0, 'G') == NULL);
        } else {
            CHECK(endF == (((uint64_t)g->LBAStart_high << 32) | g->LBAStart));
            checkNewPartition(FATXOpenDrive(0, 'G'), 'G');
        }
    }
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
    tsaHarddiskInfo[0].m_dwCountSectorsTotal = SECTOR_EXTEND + 16777216;
    FATXFormatExtendedDrive(0, 5, SECTOR_EXTEND, 16777216);
}

static void testFormatFailures(void) {
    static void (*const formats[])(void) = {formatC, formatE, formatCache, formatF};
    static const char warning[]          = "[ !! ]\n";

    startTest("FATX: formatting stops at the first write error");
    for (int i = 0; i < sizeof(formats) / sizeof(formats[0]); i++) {
        for (int writes = 0;; writes++) {
            const char *firstWarning;

            resetXbox(NO_MODCHIP, false);
            tsaHarddiskInfo[0].m_enumDriveType = EDT_XBOXFS; // Skips the 1024 writes of the BRFR area
            xbox.writesLeft                    = writes;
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
        CHECK(tsaHarddiskInfo[0].m_enumDriveType != EDT_XBOXFS);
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
    FATXPartition  *partition;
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
            CHECK(writes > 40000 / 512); // Before that, not everything can be on the drive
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

void testFatx(void) {
    testFormat();
    testFormatCache();
    testFormatExtended();
    testChainMapSizes();
    testTableCopies();
    testFormatMenu();
    testFormatFailures();
    testFileSizes();
    testFolders();
    testFailures();
}
