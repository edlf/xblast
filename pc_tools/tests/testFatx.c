#include "BootFATX.h"
#include "boot.h"
#include "fakes.h"
#include "host.h"
#include "string.h"
#include "tests.h"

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
    testFileSizes();
    testFolders();
    testFailures();
}
