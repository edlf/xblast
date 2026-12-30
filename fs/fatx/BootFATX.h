// SPDX-License-Identifier: GPL-2.0-only

#ifndef _BootFATX_H_
#define _BootFATX_H_

// Definitions for FATX on-disk structures
// (c) 2001 Andrew de Quincey

#include "dirEntry.h"
#include "drivers/usb/sys/usbstorage.h"
#include "fileSource.h"
#include <stdbool.h>
#include <stdint.h>

#define SYSTEM_SIZE (0x1f400000UL) // Of C:, in bytes

#define SECTOR_EXTEND (0x00EE8AB0UL)
#define SECTOR_STORE  (0x0055F400UL)
#define SECTOR_SYSTEM (0x00465400UL)
#define SECTOR_CACHE1 (0x00000400UL)
#define SECTOR_CACHE2 (0x00177400UL)
#define SECTOR_CACHE3 (0x002EE400UL)

#define SECTORS_STORE  (SECTOR_EXTEND - SECTOR_STORE) // 0x9896B0
#define SECTORS_SYSTEM (SECTOR_STORE - SECTOR_SYSTEM)
#define SECTORS_CACHE1 (SECTOR_CACHE2 - SECTOR_CACHE1)
#define SECTORS_CACHE2 (SECTOR_CACHE3 - SECTOR_CACHE2)
#define SECTORS_CACHE3 (SECTOR_SYSTEM - SECTOR_CACHE3)


#define XboxPartitionTableEntryCount  14
#define FATX_FIRST_EXTENDED_PARTITION 5 // F:, the ones after it are G:, H:...

// XboxPartitionTable.Version
#define TABLE_VERSION_32BIT 0x00 // LBA48 v3
#define TABLE_VERSION_48BIT 0x01 // LBA48 v4, uses LBAStart_high and LBASize_high
#define TABLE_VERSION_TITAN 0x03 // The copy at the end of the drive

#define SECTORS_PER_4KB 8


#define LBA48_Partition_Table_Magic_Size 0x10
#define LBA48_Partition_Table_Magic      "****PARTINFO****"

#define LBASIZE_137GB  (0x0FFFFFFFUL - SECTOR_EXTEND) // LBA28 limited F: drive size.
#define LBASIZE_1024GB 0x7FFFFFFCUL                   // Older versions made F: that size when there's a G:

#define LBA_MAX_SIZE 0x0000FFFFFFFFFFFF

/*Taken from XBPartitionner*/
// This flag (part of PARTITION_ENTRY.pe_flags) tells you whether/not a
// partition is being used (whether/not drive G is active, for example)
#define PE_PARTFLAGS_IN_USE 0x80000000


// Drive index of the first USB drive. The ones before are IDE drives.
#define FATX_FIRST_USB_DRIVE 16

// Size of FATX partition header (boot sector/superblock)
#define FATX_PARTITION_HEADERSIZE 0x1000

// FATX partition magic
#define FATX_PARTITION_MAGIC 0x58544146 //"FATX" in ASCII.

// FATX chain table block size
#define FATX_CHAINTABLE_BLOCKSIZE 4096

// ID of the root FAT cluster
#define FATX_ROOT_FAT_CLUSTER 1

// Size of FATX directory entries
#define FATX_DIRECTORYENTRY_SIZE 0x40

// File attributes
#define FATX_FILEATTR_READONLY  0x01
#define FATX_FILEATTR_HIDDEN    0x02
#define FATX_FILEATTR_SYSTEM    0x04
#define FATX_FILEATTR_DIRECTORY 0x10
#define FATX_FILEATTR_ARCHIVE   0x20

// max filename size
#define FATX_FILENAME_MAX 42

// Default number of retry if Write to disc fails.
#define DEFAULT_WRITE_RETRY 3

#define FATX16CLUSTERSIZE 16384

#define FATX_MAX_FILES_FOLDER 4096

// This structure describes a FATX partition
typedef struct {
    int      driveId; // From FATX_FIRST_USB_DRIVE on, it's a USB drive

    // The starting byte of the partition
    uint64_t partitionStart;

    // The size of the partition in bytes
    uint64_t partitionSize;

    // The cluster size of the partition
    uint32_t clusterSize;

    // Number of clusters in the partition
    uint32_t clusterCount;

    // Size of entries in the cluster chain map
    uint32_t chainMapEntrySize;

    // Last part read from the cluster chain map table. The whole table is several MB on big partitions.
    uint8_t* chainMapCache;
    uint32_t chainMapSector, chainMapSectorCount;   // 0 sectors if there's nothing in it
    uint32_t firstChangedSector, lastChangedSector; // Of the table too. Only valid if isChainMapChanged is set.
    bool     isChainMapChanged;                     // These sectors aren't on the disk yet

    // Address of cluster 1
    uint64_t cluster1Address;

    // There's no free cluster up to this one. Saves looking at them again for each new file.
    uint32_t noFreeUntil;

    // Free clusters up to countedUntil. FATXGetFreeSpace() counts the rest.
    uint32_t freeCount, countedUntil;

    // The cluster size is a guess. Good enough for reading, but nothing should be written.
    bool     isReadOnly;

} FATXPartition;

typedef struct { // Also known as FATX SuperBlock.
    uint32_t magic;
    uint32_t volumeID;
    uint32_t clusterSize;
    uint16_t nbFAT;
    uint32_t unknown;
    uint8_t  unused[0xfee];
} __attribute__((packed)) PARTITIONHEADER; // For a total of 4096(0x1000) bytes.

// A file that is written piece by piece. Several can be written at the same time.
typedef struct {
    FATXPartition* partition;
    int            folderCluster;
    char           name[FATX_FILENAME_MAX + 1];
    uint8_t*       cluster; // The end of the file, that isn't on the disk yet
    uint32_t       clusterUsed;
    uint32_t       firstCluster, lastCluster; // 0 if there's none
    uint32_t       size;
    uint32_t       unflushedSize; // Of the clusters that may still be in the drive's cache

    // From FATXContinueFile(), 0 for a new file
    uint32_t       oldSize;
    uint32_t       oldFirstCluster, oldLastCluster;
    bool           isInOldCluster; // cluster is still the last one of the old part
} FATXNewFile;

typedef struct {
    int      clusterId; // The first one
    uint32_t fileSize;
    uint8_t* buffer; // The content, only set by LoadFATXFile()
} FATXFILEINFO;

// Taken from ReactOS' vfat.h source and Xbox-Linux archives.
typedef struct {
    uint8_t  FilenameLength;
    uint8_t  Attrib;
    char     Filename[FATX_FILENAME_MAX];
    uint32_t FirstCluster;
    uint32_t FileSize;
    uint16_t UpdateTime;
    uint16_t UpdateDate;
    uint16_t CreationTime;
    uint16_t CreationDate;
    uint16_t AccessTime;
    uint16_t AccessDate;
} __attribute__((packed)) FATXDIRINFO; // For a total of 64 bytes.

typedef struct
{
    uint8_t  Name[16];
    uint32_t Flags;
    uint32_t LBAStart;
    uint32_t LBASize;
    uint16_t LBAStart_high;
    uint16_t LBASize_high;
} XboxPartitionTableEntry;

typedef struct
{
    uint8_t                 Magic[LBA48_Partition_Table_Magic_Size];
    uint8_t                 Version;
    uint8_t                 Res0[31];
    XboxPartitionTableEntry TableEntries[XboxPartitionTableEntryCount];
    uint8_t                 Res1[16]; // Written as a whole sector
} XboxPartitionTable;

// Partition Table
bool           FATXSetBRFR(const uint8_t driveId);
bool           FATXCheckBRFR(const uint8_t driveId);    // Sets the type of the drive if it's an Xbox one. False if it can't be read.
uint64_t       FATXGetUsableEnd(const uint8_t driveId); // Partitions have to end there, the table is after it
bool           FATXReadPartitionTable(const uint8_t driveId, XboxPartitionTable* table);
bool           FATXIsExtendedPartition(const uint8_t driveId, const XboxPartitionTable* table, const uint8_t partition); // In use, and between E: and the end of the drive
char           FATXGetExtendedLetter(const uint8_t partition);
uint64_t       FATXGetEntryStart(const XboxPartitionTableEntry* entry); // In sectors, the size too
uint64_t       FATXGetEntrySize(const XboxPartitionTableEntry* entry);
bool           FATXCheckMBR(const uint8_t driveId);
bool           FATXSetMBR(const uint8_t driveId, const XboxPartitionTable* p_table);
void           FATXSetInitMBR(const uint8_t driveId);
bool           FATXIsTableMissing(const uint8_t driveId);                       // Not in sector 0 of an Xbox drive. It may still have the other copy.
bool           FATXFindTable(const uint8_t driveId, XboxPartitionTable* table); // Made from the F: and G: on the drive if there's none. False if something can't be read.

// Format
uint32_t       CalculateClusterSize(const uint64_t lba_size);
void           FATXFormatCacheDrives(const uint8_t driveId, const bool verbose);
void           FATXFormatDriveC(const uint8_t driveId, const bool verbose);
void           FATXFormatDriveE(const uint8_t driveId, const bool verbose);
void           FATXFormatExtendedDrive(const uint8_t driveId, const uint8_t partition, const uint64_t lbaStart, const uint64_t lbaSize); // Adds it to the partition table. Removes the ones that were there.
void           FATXFormatExistingDrive(const uint8_t driveId, const uint8_t partition);                                                  // Where the partition table says it is

// Open/Close. NULL if there's no valid FATX partition.
FATXPartition* OpenFATXPartition(const uint8_t driveId, uint64_t partitionOffset, uint64_t partitionSize);
FATXPartition* FATXOpenDrive(const uint8_t driveId, const char letter);                 // C, E, F, G, or the cache drives X, Y and Z
FATXPartition* FATXOpenUSBDrive(const uint32_t usbDrive, const USB_STORAGE_INFO* info); // After UsbStorageOpen()
void           CloseFATXPartition(FATXPartition* partition);

// In bytes. The whole chain map has to be read the first time, that can be several MB: no more than maxLength bytes of it
// are read at once. Returns 1 when it's done, 0 if there's more to read, or -1 if it fails.
int            FATXGetFreeSpace(FATXPartition* partition, uint32_t maxLength, uint64_t* size);

// File/folder OPs
// A path has \ or / between the folders. Upper and lower case are the same.
bool           LoadFATXFile(FATXPartition* partition, const char* path, FATXFILEINFO* fileinfo); // From the root folder. Free the buffer afterwards.
bool           FATXFindFile(FATXPartition* partition, const char* path, int folderCluster, FATXFILEINFO* fileinfo);
int            FATXReadDir(FATXPartition* partition, uint32_t clusterId, DirEntry* entries, int maxEntries);
int            FATXFind(FATXPartition* partition, int folderCluster, const char* name, DirEntry* result); // 1 if found, 0 if not, or -1 if the folder can't be read
int            FATXMakeDir(FATXPartition* partition, int parentCluster, const char* name);
bool           FATXWriteFile(FATXPartition* partition, int folderCluster, const char* name, const uint8_t* data, uint32_t size);
bool           FATXWriteFileFrom(FATXPartition* partition, int folderCluster, const char* name, const FileSource* source, uint32_t size);
bool           FATXReadNext(FATXPartition* partition, const DirEntry* file, FilePosition* position, uint8_t* buffer, uint32_t length); // length is a multiple of 512, except at the end
bool           FATXSeek(FATXPartition* partition, const DirEntry* file, FilePosition* position, uint32_t offset);                      // offset is a multiple of 512, or the end
bool           FATXDelete(FATXPartition* partition, int folderCluster, const DirEntry* file);                                          // Folders have to be empty
bool           FATXRename(FATXPartition* partition, int folderCluster, const DirEntry* file, const char* newName);                     // Never replaces a file
bool           FATXSetDate(FATXPartition* partition, int folderCluster, const DirEntry* file, uint16_t date, uint16_t time);           // The same format as in DirEntry

// To another folder of the same drive, or a new name. Never replaces a file. A folder can't be moved into itself or a
// folder inside it, that has to be checked before.
bool           FATXMove(FATXPartition* partition, int folderCluster, const DirEntry* file, int newFolderCluster, const char* newName);

// Writing a file without knowing its size. It isn't in the folder until FATXFinishFile(), which replaces the old one.
// The folder must not be deleted until then. Always call one of the last two after one of the first two returned true.
bool           FATXStartFile(FATXPartition* partition, int folderCluster, const char* name, FATXNewFile* file);
bool           FATXContinueFile(FATXPartition* partition, int folderCluster, const DirEntry* existing, FATXNewFile* file); // At its end. The old part never changes.
bool           FATXAppend(FATXNewFile* file, const uint8_t* data, uint32_t length);
bool           FATXFinishFile(FATXNewFile* file);
void           FATXCancelFile(FATXNewFile* file);

#endif // _BootFATX_H_
