#include "BootFAT.h"
#include "BootFATX.h"
#include "EepromEditMenuActions.h"
#include "FlashMenuActions.h"
#include "XBlastScriptMenuActions.h"
#include "drivers/usb/sys/usbstorage.h"
#include "drivers/usb/usb_wrapper.h"
#include "fakes.h"
#include "host.h"
#include "lpcmod_v1.h"
#include "tests.h"

// A drive that follows the bulk-only protocol and complains if the driver doesn't.

#define SECTOR_COUNT 1000
#define DISK_SIZE    (3 * 1024 * 1024) // FAT16 needs more than 4084 clusters
#define EP_IN        1
#define EP_OUT       2

typedef enum { PHASE_COMMAND,
               PHASE_DATA,
               PHASE_STATUS,
               PHASE_BROKEN } Phase; // Only a reset helps

typedef enum { FAULT_NONE,
               FAULT_COMMAND_STALL,
               FAULT_DATA_ERROR,
               FAULT_STATUS_STALL,
               FAULT_STATUS_EMPTY,
               FAULT_STATUS_TAG,
               FAULT_STATUS_PHASE,
               FAULT_STATUS_RESIDUE } Fault;

static struct {
    bool          unplugged;
    unsigned int  sectorSize;
    unsigned int  lastSector;
    unsigned char type;
    bool          noInquiry;
    bool          noFlush;
    bool          writeProtected;
    bool          noMedium;
    int           notReady;   // For that many commands
    unsigned int  attentions; // One hex digit each: 8 = medium changed, 9 = reset
    unsigned int  badSector;

    Fault         fault;
    int           faultCount;

    Phase         phase;
    bool          halted[2]; // Out, in
    unsigned int  tag;
    unsigned int  wanted;
    bool          isIn;
    unsigned char status;
    unsigned char sense[2];
    unsigned char reply[65536];
    unsigned int  replyLength;
    unsigned int  writeSector;
    unsigned char disk[DISK_SIZE]; // Only the first SECTOR_COUNT are used, except for FAT

    // What the driver did
    unsigned int  transfers;
    unsigned int  resets;
    unsigned int  flushes;
    unsigned int  longest;
    unsigned int  commands[256];
} drive;

static struct usb_driver        *driver;
static struct usb_device         device;
static struct usb_interface      interfaces[USB_STORAGE_MAX_DRIVES + 1];
static struct usb_host_interface setting;
static struct usb_host_endpoint  endpoints[2];
static bool                      isLocked, isStopped;
static unsigned int              now;
static unsigned char             data[SECTOR_COUNT * 512], expected[SECTOR_COUNT * 512];

// What the driver uses

int                              usb_register(struct usb_driver *newDriver) {
    driver = newDriver;
    return 0;
}

void usb_deregister(struct usb_driver *oldDriver) {
    driver = NULL;
}

bool USBLock(unsigned char *mask) {
    if (isLocked || isStopped) {
        return false;
    }
    isLocked = true;
    *mask    = 0x5A;
    return true;
}

void USBUnlock(unsigned char mask) {
    CHECK(isLocked && mask == 0x5A);
    isLocked = false;
}

unsigned int getMS(void) {
    return now;
}

unsigned int getElapsedTimeSince(unsigned int start) {
    return now - start;
}

int my_schedule_timeout(int time) {
    now += time;
    return 0;
}

static bool hasFault(Fault fault) {
    if (drive.fault != fault || drive.faultCount == 0) {
        return false;
    }
    drive.faultCount--;
    return true;
}

static void fail(unsigned char key, unsigned char code) {
    drive.status      = 1;
    drive.sense[0]    = key;
    drive.sense[1]    = code;
    drive.replyLength = 0;
}

static void putBE32(unsigned char *to, unsigned int value) {
    for (int i = 0; i < 4; i++) {
        to[i] = value >> (24 - i * 8);
    }
}

static void execute(const unsigned char *command) {
    const unsigned int sector = (command[2] << 24) | (command[3] << 16) | (command[4] << 8) | command[5];
    const unsigned int length = ((command[7] << 8) | command[8]) * drive.sectorSize;

    drive.commands[command[0]]++;
    drive.status      = 0;
    drive.replyLength = 0;
    memset(drive.reply, 0, 64);

    if (command[0] == 0x12) {
        if (drive.noInquiry) {
            fail(5, 0x20);
            return;
        }
        drive.reply[0] = drive.type;
        memcpy(&drive.reply[8], "ACME    Stick\x01 2000     1.00", 28);
        drive.replyLength = 36;
        return;
    }
    if (command[0] == 0x03) {
        drive.reply[0]    = 0x70;
        drive.reply[2]    = drive.sense[0];
        drive.reply[12]   = drive.sense[1];
        drive.replyLength = 18;
        return;
    }

    if (drive.attentions) {
        fail(6, 0x20 + (drive.attentions & 15));
        drive.attentions >>= 4;
        return;
    }
    if (drive.noMedium) {
        fail(2, 0x3A);
        return;
    }
    if (drive.notReady) {
        drive.notReady--;
        fail(2, 0x04);
        return;
    }

    switch (command[0]) {
    case 0x00:
        break;
    case 0x25:
        putBE32(&drive.reply[0], drive.lastSector);
        putBE32(&drive.reply[4], drive.sectorSize);
        drive.replyLength = 8;
        break;
    case 0x28:
    case 0x2A:
        CHECK(length != 0 && length == drive.wanted && length <= sizeof(drive.reply));
        CHECK(sector * drive.sectorSize + length <= sizeof(drive.disk));
        if (length > drive.longest) {
            drive.longest = length;
        }
        if (drive.badSector >= sector && drive.badSector < sector + length / drive.sectorSize) {
            fail(3, 0x11);
        } else if (command[0] == 0x2A) {
            drive.writeSector = sector;
            if (drive.writeProtected) {
                fail(7, 0x27);
            }
        } else {
            memcpy(drive.reply, &drive.disk[sector * drive.sectorSize], length);
            drive.replyLength = length;
        }
        break;
    case 0x35:
        drive.flushes++;
        if (drive.noFlush) {
            fail(5, 0x20);
        }
        break;
    default:
        CHECK(!"known command");
    }
}

static int stall(bool in) {
    drive.halted[in] = true;
    return -EPIPE;
}

static int transferCommand(const unsigned char *command, int length) {
    unsigned int signature;

    memcpy(&signature, command, 4);
    CHECK(length == 31 && signature == 0x43425355);
    CHECK(command[13] == 0 && command[14] >= 6 && command[14] <= 16);
    if (hasFault(FAULT_COMMAND_STALL)) {
        drive.phase = PHASE_BROKEN;
        return stall(false);
    }
    memcpy(&drive.tag, &command[4], 4);
    memcpy(&drive.wanted, &command[8], 4);
    drive.isIn = command[12] == 0x80;
    execute(&command[15]);
    drive.phase = drive.wanted ? PHASE_DATA : PHASE_STATUS;
    return 0;
}

static int transferStatus(unsigned char *status, int length, int *actual) {
    unsigned int signature = 0x53425355, tag = drive.tag, residue = 0;

    CHECK(length == 13);
    if (hasFault(FAULT_STATUS_STALL)) {
        return stall(true);
    }
    if (hasFault(FAULT_STATUS_EMPTY)) {
        return 0;
    }
    drive.phase = PHASE_COMMAND;
    if (hasFault(FAULT_STATUS_TAG)) {
        tag--;
        drive.phase = PHASE_BROKEN;
    }
    if (hasFault(FAULT_STATUS_PHASE)) {
        drive.status = 2;
        drive.phase  = PHASE_BROKEN;
    }
    if (hasFault(FAULT_STATUS_RESIDUE)) {
        residue = 512;
    }
    memcpy(&status[0], &signature, 4);
    memcpy(&status[4], &tag, 4);
    memcpy(&status[8], &residue, 4);
    status[12] = drive.status;
    *actual    = 13;
    return 0;
}

int usb_bulk_msg(struct usb_device *dev, unsigned int pipe, void *buffer, int length, int *actual, int timeout) {
    const bool in = usb_pipein(pipe) != 0;

    drive.transfers++;
    CHECK(isLocked && dev == &device && timeout > 0);
    CHECK(usb_pipebulk(pipe) && usb_pipeendpoint(pipe) == (in ? EP_IN : EP_OUT));
    *actual = 0;
    if (drive.unplugged) {
        return -ETIMEDOUT;
    }
    if (drive.halted[in]) {
        return -EPIPE;
    }

    switch (drive.phase) {
    case PHASE_COMMAND:
        CHECK(!in);
        *actual = length;
        return transferCommand(buffer, length);
    case PHASE_DATA:
        CHECK(in == drive.isIn && length == drive.wanted);
        if (hasFault(FAULT_DATA_ERROR)) {
            drive.phase = PHASE_BROKEN;
            return -EILSEQ;
        }
        drive.phase = PHASE_STATUS;
        if (drive.status) {
            return stall(in);
        }
        if (in) {
            *actual = length < drive.replyLength ? length : drive.replyLength;
            memcpy(buffer, drive.reply, *actual);
        } else {
            *actual = length;
            memcpy(&drive.disk[drive.writeSector * drive.sectorSize], buffer, length);
        }
        return 0;
    case PHASE_STATUS:
        CHECK(in);
        return transferStatus(buffer, length, actual);
    default:
        return stall(in);
    }
}

int usb_clear_halt(struct usb_device *dev, int pipe) {
    if (drive.unplugged) {
        return -ETIMEDOUT;
    }
    drive.halted[usb_pipein(pipe) != 0] = false;
    return 0;
}

int usb_control_msg(struct usb_device *dev, unsigned int pipe, __u8 request, __u8 type, __u16 value, __u16 index, void *buffer, __u16 size, int timeout) {
    CHECK(request == 0xFF && type == 0x21 && value == 0 && index == 3 && size == 0);
    if (drive.unplugged) {
        return -ETIMEDOUT;
    }
    drive.resets++;
    drive.phase = PHASE_COMMAND;
    return 0;
}

// Tests

static int plug(int i) {
    interfaces[i].altsetting = &setting;
    interfaces[i].dev.parent = &device.dev;
    return driver->probe(&interfaces[i], driver->id_table);
}

static void unplug(int i) {
    driver->disconnect(&interfaces[i]);
}

static void newDrive(unsigned char subClass) {
    memset(&drive, 0, sizeof(drive));
    drive.sectorSize = 512;
    drive.lastSector = SECTOR_COUNT - 1;
    drive.badSector  = 0xFFFFFFFF;
    for (int i = 0; i < sizeof(expected); i++) {
        drive.disk[i] = i ^ (i >> 8) ^ (i >> 16);
    }
    memcpy(expected, drive.disk, sizeof(expected));

    memset(&setting, 0, sizeof(setting));
    memset(endpoints, 0, sizeof(endpoints));
    setting.endpoint                   = endpoints;
    setting.desc.bNumEndpoints         = 2;
    setting.desc.bInterfaceNumber      = 3;
    setting.desc.bInterfaceSubClass    = subClass;
    endpoints[0].desc.bEndpointAddress = 0x80 | EP_IN;
    endpoints[0].desc.bmAttributes     = USB_ENDPOINT_XFER_BULK;
    endpoints[1].desc.bEndpointAddress = EP_OUT;
    endpoints[1].desc.bmAttributes     = USB_ENDPOINT_XFER_BULK;
}

static bool canRead(unsigned int sector, unsigned int count) {
    memset(data, 0xEE, sizeof(data));
    return UsbStorageRead(0, sector, count, data) == 0 &&
           memcmp(data, &expected[sector * drive.sectorSize], count * drive.sectorSize) == 0;
}

static void testUse(void) {
    USB_STORAGE_INFO info;

    startTest("USB storage: open, read and write");
    newDrive(6);
    drive.attentions = 0x98;
    drive.notReady   = 3;
    CHECK(!UsbStorageIsAttached(0) && UsbStorageOpen(0, &info) == -ENODEV);
    CHECK(plug(0) == 0);
    CHECK(drive.transfers == 0); // Nothing that could hold up the boot
    CHECK(UsbStorageIsAttached(0) && !UsbStorageIsAttached(1) && !UsbStorageIsAttached(USB_STORAGE_MAX_DRIVES));
    CHECK(UsbStorageRead(0, 0, 1, data) == -ESTALE);
    CHECK(UsbStorageOpen(0, &info) == 0);
    CHECK(info.sectorSize == 512 && info.sectorCount == SECTOR_COUNT && !info.isMemoryUnit);
    CHECK(strcmp(info.name, "ACME Stick? 2000") == 0);

    CHECK(canRead(0, 1));
    CHECK(canRead(7, 129));
    CHECK(canRead(0, SECTOR_COUNT));
    CHECK(drive.longest == 65536);
    CHECK(UsbStorageRead(0, SECTOR_COUNT - 1, 2, data) == -EINVAL);
    CHECK(UsbStorageRead(0, SECTOR_COUNT + 1, 1, data) == -EINVAL);
    CHECK(UsbStorageRead(0, 1, 0xFFFFFFFF, data) == -EINVAL);

    memset(&expected[100 * 512], 0x77, 300 * 512);
    CHECK(UsbStorageWrite(0, 100, 300, &expected[100 * 512]) == 0);
    CHECK(memcmp(drive.disk, expected, sizeof(expected)) == 0);
    CHECK(UsbStorageFlush(0) == 0 && drive.flushes == 1);
    drive.noFlush = true;
    CHECK(UsbStorageFlush(0) == 0);
    CHECK(drive.resets == 0);

    CHECK(UsbStorageReadBytes(0, 1000, 5000, data) == 0 && memcmp(data, &expected[1000], 5000) == 0);
    CHECK(UsbStorageReadBytes(0, 1024, 512, data) == 0 && memcmp(data, &expected[1024], 512) == 0);
    CHECK(UsbStorageReadBytes(0, 700, 10, data) == 0 && memcmp(data, &expected[700], 10) == 0);
    CHECK(UsbStorageReadBytes(0, sizeof(expected) - 1, 1, data) == 0 && data[0] == expected[sizeof(expected) - 1]);
    CHECK(UsbStorageReadBytes(0, sizeof(expected) - 1, 2, data) == -EINVAL);
    CHECK(UsbStorageReadBytes(0, 0x20000000000ULL, 1, data) == -EINVAL);

    isStopped = true;
    CHECK(UsbStorageRead(0, 0, 1, data) == -EBUSY);
    isStopped = false;
    unplug(0);
    CHECK(!UsbStorageIsAttached(0) && UsbStorageRead(0, 0, 1, data) == -ENODEV);
}

static void testRefusals(void) {
    USB_STORAGE_INFO info;

    startTest("USB storage: errors reported by the drive");
    newDrive(6);
    plug(0);
    drive.noMedium = true;
    CHECK(UsbStorageOpen(0, &info) == -ENOMEDIUM);
    drive.noMedium   = false;
    drive.attentions = 0x8;
    CHECK(UsbStorageOpen(0, &info) == 0);

    drive.writeProtected = true;
    CHECK(UsbStorageWrite(0, 0, 1, data) == -EROFS);
    drive.badSector = 200;
    CHECK(UsbStorageRead(0, 150, 100, data) == -EIO);
    CHECK(canRead(300, 10));

    // A reset doesn't matter, but another card isn't the one that was opened
    drive.attentions = 0x9;
    CHECK(canRead(0, 10));
    drive.attentions = 0x8;
    CHECK(UsbStorageRead(0, 0, 10, data) == -ESTALE);
    CHECK(UsbStorageRead(0, 0, 10, data) == -ESTALE);
    CHECK(UsbStorageWrite(0, 0, 10, data) == -ESTALE);
    CHECK(UsbStorageOpen(0, &info) == 0 && canRead(0, 10));

    drive.notReady = 1000000;
    CHECK(UsbStorageOpen(0, &info) == -EBUSY);
    drive.notReady = 0;

    drive.type     = 5; // CD-ROM
    CHECK(UsbStorageOpen(0, &info) == -EOPNOTSUPP && UsbStorageRead(0, 0, 1, data) == -ESTALE);
    drive.type       = 0;
    drive.sectorSize = 520;
    CHECK(UsbStorageOpen(0, &info) == -EOPNOTSUPP);
    drive.sectorSize = 512;
    drive.lastSector = 0xFFFFFFFF;
    CHECK(UsbStorageOpen(0, &info) == -EOPNOTSUPP);
    drive.lastSector = SECTOR_COUNT - 1;
    drive.noInquiry  = true;
    CHECK(UsbStorageOpen(0, &info) == 0 && info.name[0] == 0);
    CHECK(drive.resets == 0);
    unplug(0);
}

static void testFaults(void) {
    USB_STORAGE_INFO info;

    startTest("USB storage: recovers from transfer errors");
    for (Fault fault = FAULT_COMMAND_STALL; fault <= FAULT_STATUS_RESIDUE; fault++) {
        const bool needsReset = fault != FAULT_STATUS_STALL && fault != FAULT_STATUS_EMPTY && fault != FAULT_STATUS_RESIDUE;

        newDrive(6);
        plug(0);
        CHECK(UsbStorageOpen(0, &info) == 0);
        drive.fault      = fault;
        drive.faultCount = 1;
        if (fault == FAULT_STATUS_RESIDUE) {
            // Not everything was written, even though the drive took it all
            CHECK(UsbStorageWrite(0, 0, 10, expected) == -EIO);
        } else {
            CHECK(canRead(10, 200));
        }
        CHECK(drive.faultCount == 0 && drive.resets == needsReset);

        // It has to end if the drive keeps doing it
        drive.faultCount = 1000;
        CHECK(UsbStorageRead(0, 0, 1, data) == -EIO);
        CHECK(drive.faultCount > 990);
        drive.faultCount = 0;
        drive.halted[0] = drive.halted[1] = false;
        CHECK(canRead(10, 200));
        unplug(0);
    }

    startTest("USB storage: unplugged while in use");
    newDrive(6);
    plug(0);
    CHECK(UsbStorageOpen(0, &info) == 0);
    drive.unplugged = true;
    CHECK(UsbStorageRead(0, 0, 1, data) == -ENODEV);
    drive.transfers = 0;
    CHECK(UsbStorageRead(0, 0, 1, data) == -ENODEV && UsbStorageOpen(0, &info) == -ENODEV);
    CHECK(drive.transfers == 0); // Each one could take many seconds
    unplug(0);
    drive.unplugged = false;
    plug(0);
    CHECK(UsbStorageRead(0, 0, 1, data) == -ESTALE);
    CHECK(UsbStorageOpen(0, &info) == 0 && canRead(0, 10));
    unplug(0);
}

static void testMemoryUnit(void) {
    USB_STORAGE_INFO info;
    unsigned int     total = 0;

    startTest("USB storage: Xbox memory unit");
    newDrive(0x42);
    drive.sectorSize = 4096;
    drive.lastSector = sizeof(expected) / 4096 - 1;
    drive.notReady   = 2;
    plug(0);
    CHECK(UsbStorageOpen(0, &info) == 0);
    CHECK(info.isMemoryUnit && info.sectorSize == 4096 && info.sectorCount == drive.lastSector + 1);
    CHECK(canRead(3, 40));
    CHECK(UsbStorageReadBytes(0, 512, 512, data) == 0 && memcmp(data, &expected[512], 512) == 0);
    CHECK(UsbStorageReadBytes(0, 5000, 100000, data) == 0 && memcmp(data, &expected[5000], 100000) == 0);
    memset(&expected[5 * 4096], 0x33, 20 * 4096);
    CHECK(UsbStorageWrite(0, 5, 20, &expected[5 * 4096]) == 0);
    CHECK(memcmp(drive.disk, expected, sizeof(expected)) == 0);
    CHECK(UsbStorageFlush(0) == 0);
    drive.badSector = 1;
    CHECK(UsbStorageRead(0, 0, 4, data) == -EIO);

    // The original software doesn't send anything else
    for (int i = 0; i < 256; i++) {
        total += drive.commands[i];
    }
    CHECK(total == drive.commands[0x25] + drive.commands[0x28] + drive.commands[0x2A]);
    unplug(0);
}

static void testPlugging(void) {
    startTest("USB storage: many drives");
    newDrive(6);
    for (int i = 0; i < USB_STORAGE_MAX_DRIVES; i++) {
        CHECK(plug(i) == 0);
    }
    CHECK(plug(USB_STORAGE_MAX_DRIVES) < 0);
    unplug(USB_STORAGE_MAX_DRIVES);
    unplug(2);
    CHECK(!UsbStorageIsAttached(2) && UsbStorageIsAttached(3));
    CHECK(plug(2) == 0 && UsbStorageIsAttached(2));
    for (int i = 0; i < USB_STORAGE_MAX_DRIVES; i++) {
        unplug(i);
        CHECK(!UsbStorageIsAttached(i));
    }

    endpoints[1].desc.bmAttributes = USB_ENDPOINT_XFER_INT;
    CHECK(plug(0) < 0 && !UsbStorageIsAttached(0));
}

#define SCRIPT_LINES 4000 // Several clusters

static char script[SCRIPT_LINES * 11 + 1];

// Made on the HDD, as nothing is written to USB drives
static void putFilesOnDrive(uint32_t clusterSize) {
    const uint64_t   start  = (uint64_t)SECTOR_CACHE1 * 512;
    PARTITIONHEADER *header = (PARTITIONHEADER *)data;
    FATXPartition   *partition;
    int              folder;

    resetXbox(SYSCON_ID_V1, false);
    memset(data, 0xFF, sizeof(data));
    header->magic       = FATX_PARTITION_MAGIC;
    header->clusterSize = 32;
    memset(&data[4096], 0, 4096);
    memset(&data[4096], 0xFF, 4);
    CHECK(hostWriteDisk(start, data, sizeof(data)));

    for (int i = 0; i < SCRIPT_LINES; i++) {
        sprintf(&script[i * 11], "RUN(%d)\n", 10000 + i);
    }
    partition = OpenFATXPartition(0, SECTOR_CACHE1, sizeof(data));
    folder    = FATXMakeDir(partition, FATXMakeDir(partition, FATX_ROOT_FAT_CLUSTER, "XBlast"), "files");
    CHECK(FATXWriteFile(partition, folder, "usb.script", (unsigned char *)script, SCRIPT_LINES * 11));
    CloseFATXPartition(partition);

    CHECK(hostReadDisk(start, drive.disk, sizeof(expected)));
    header = (PARTITIONHEADER *)drive.disk;
    CHECK(header->clusterSize == 32);
    header->clusterSize = clusterSize;
    formatDisk();
}

static void testBrowser(void) {
    static const struct {
        unsigned char subClass;
        unsigned int  sectorSize;
        uint32_t      clusterSize;
    } drives[] = {
        {   6,  512, 32},
        {   6,  512,  4}, // Copy of a memory unit
        {0x42, 4096,  4},
        {0x42,  512, 32},
    };
    USB_STORAGE_INFO info;
    FATXPartition   *partition;

    startTest("File browser: USB drives");
    for (int i = 0; i < sizeof(drives) / sizeof(drives[0]); i++) {
        newDrive(drives[i].subClass);
        putFilesOnDrive(drives[i].clusterSize);
        drive.sectorSize = drives[i].sectorSize;
        drive.lastSector = sizeof(expected) / drive.sectorSize - 1;
        plug(0);
        SELECT("usb0:|[XBlast]|[files]|usb.script", runScriptFromHDD(NULL));
        CHECK(lastScriptSize == SCRIPT_LINES * 11 && memcmp(lastScript, script, SCRIPT_LINES * 11 - 1) == 0);
        CHECK(contains(menusShown, "<Select drive>C:;E:;usb0:;<usb0:\\>[XBlast];<usb0:\\XBlast>[files];"));
        CHECK(drive.commands[0x2A] == 0);

        CHECK(UsbStorageOpen(0, &info) == 0);
        partition = FATXOpenUSBDrive(0, &info);
        CHECK(partition != NULL && FATXMakeDir(partition, FATX_ROOT_FAT_CLUSTER, "new") == -1);
        CHECK(FATXWriteFile(partition, FATX_ROOT_FAT_CLUSTER, "new", data, 1) == false && drive.commands[0x2A] == 0);

        // Another drive in the same place can have other files
        unplug(0);
        plug(0);
        CHECK(FATXReadDir(partition, FATX_ROOT_FAT_CLUSTER, (DirEntry *)data, 1) == -1);
        unplug(0);
        CHECK(FATXReadDir(partition, FATX_ROOT_FAT_CLUSTER, (DirEntry *)data, 1) == -1);
        CloseFATXPartition(partition);
    }

    // Numbers don't change when another drive is removed
    plug(0);
    plug(1);
    unplug(0);
    SELECT("usb1:|[XBlast]|[files]|usb.script", runScriptFromHDD(NULL));
    CHECK(contains(menusShown, "E:;usb1:;"));
    unplug(1);

    startTest("File browser: USB drives that can't be used");
    newDrive(6);
    plug(0);
    SELECT("usb0:", flashFromHDD(NULL));
    CHECK(contains(screen, "No readable FAT32"));
    drive.noMedium = true;
    SELECT("usb0:", restoreEEPROMFromFile(NULL));
    CHECK(contains(screen, "no card"));
    drive.unplugged = true;
    SELECT("usb0:", runScriptFromHDD(NULL));
    CHECK(contains(screen, "isn't connected"));

    tsaHarddiskInfo[0].m_fDriveExists = 0;
    SELECT("", runScriptFromHDD(NULL));
    CHECK(contains(menusShown, "<Select drive>usb0:;") && contains(menusShown, "C:") == false);
    unplug(0);
    SELECT("", runScriptFromHDD(NULL));
    CHECK(contains(menusShown, "<Select drive>No drive connected;"));
}

// A small FAT formatter. Files are scattered: each cluster is followed by the one before it, then every other run by the next.

typedef struct {
    int          bits;
    unsigned int driveSectorSize;
    unsigned int sectorSize;
    unsigned int sectorsPerCluster;
    unsigned int partition; // Its first sector, 0 without a partition table
    unsigned int activeTable;
} FATLayout;

static struct {
    const FATLayout *layout;
    unsigned char   *start, *tables, *root, *clusters;
    unsigned int     clusterSize, clusterCount, tableSize;
    unsigned int     used; // Last cluster in use
} fat;

static void put16(unsigned char *where, unsigned int value) {
    where[0] = value;
    where[1] = value >> 8;
}

static void put32(unsigned char *where, uint32_t value) {
    put16(where, value);
    put16(&where[2], value >> 16);
}

static void setTableEntry(unsigned int cluster, uint32_t value) {
    unsigned char *table = &fat.tables[fat.layout->activeTable * fat.tableSize];

    if (fat.layout->bits == 32) {
        put32(&table[cluster * 4], value | 0xA0000000); // The highest 4 bits have to be ignored
    } else if (fat.layout->bits == 16) {
        put16(&table[cluster * 2], value);
    } else if (cluster & 1) {
        table[cluster * 3 / 2]     = (table[cluster * 3 / 2] & 0x0F) | value << 4;
        table[cluster * 3 / 2 + 1] = value >> 4;
    } else {
        table[cluster * 3 / 2]     = value;
        table[cluster * 3 / 2 + 1] = (table[cluster * 3 / 2 + 1] & 0xF0) | (value >> 8 & 0x0F);
    }
}

static unsigned char *fatCluster(unsigned int cluster) {
    return &fat.clusters[(cluster - 2) * fat.clusterSize];
}

// Clusters come in groups of 4, used in this order: 2 3 1 0. Some follow each other, some don't.
static unsigned int pickCluster(unsigned int index) {
    static const unsigned int order[] = {2, 3, 1, 0};
    return (index & ~3) + order[index & 3];
}

static unsigned int storeData(const void *source, unsigned int size) {
    const unsigned int count = (size + fat.clusterSize - 1) / fat.clusterSize;
    const unsigned int base  = fat.used + 1;

    for (unsigned int i = 0; i < count; i++) {
        const unsigned int cluster = base + pickCluster(i);

        memcpy(fatCluster(cluster), (const char *)source + i * fat.clusterSize, i == count - 1 ? size - i * fat.clusterSize : fat.clusterSize);
        setTableEntry(cluster, i == count - 1 ? 0x0FFFFFFF : base + pickCluster(i + 1));
    }
    fat.used += (count + 3) & ~3;
    CHECK(fat.used < fat.clusterCount);
    return base + pickCluster(0);
}

static void formatFAT(const FATLayout *layout) {
    const unsigned int size     = DISK_SIZE - layout->partition * layout->driveSectorSize;
    const unsigned int sectors  = size / layout->sectorSize;
    const unsigned int rootSize = layout->bits == 32 ? 0 : 512 * 32;
    const unsigned int reserved = 3;
    unsigned char     *boot;

    newDrive(6);
    drive.sectorSize = layout->driveSectorSize;
    drive.lastSector = DISK_SIZE / drive.sectorSize - 1;
    memset(drive.disk, 0, sizeof(drive.disk));
    if (layout->partition != 0) {
        memset(drive.disk, 0x90, 446);
        drive.disk[446 + 16 + 4] = 0x0C; // The second entry
        put32(&drive.disk[446 + 16 + 8], layout->partition);
        put32(&drive.disk[446 + 16 + 12], size / layout->driveSectorSize);
        put16(&drive.disk[510], 0xAA55);
    }

    boot             = &drive.disk[layout->partition * layout->driveSectorSize];
    fat.layout       = layout;
    fat.start        = boot;
    fat.clusterSize  = layout->sectorSize * layout->sectorsPerCluster;
    fat.tableSize    = ((size / fat.clusterSize + 2) * layout->bits / 8 / layout->sectorSize + 1) * layout->sectorSize;
    fat.tables       = &boot[reserved * layout->sectorSize];
    fat.root         = &fat.tables[2 * fat.tableSize];
    fat.clusters     = &fat.root[rootSize];
    fat.used         = 1;
    fat.clusterCount = (size - (fat.clusters - boot)) / fat.clusterSize;

    put16(&boot[11], layout->sectorSize);
    boot[13] = layout->sectorsPerCluster;
    put16(&boot[14], reserved);
    boot[16] = 2;
    put16(&boot[17], rootSize / 32);
    put16(&boot[19], sectors < 0x10000 && layout->bits != 32 ? sectors : 0);
    boot[21] = 0xF8;
    put16(&boot[22], layout->bits == 32 ? 0 : fat.tableSize / layout->sectorSize);
    put32(&boot[32], sectors < 0x10000 && layout->bits != 32 ? 0 : sectors);
    if (layout->bits == 32) {
        put32(&boot[36], fat.tableSize / layout->sectorSize);
        put16(&boot[40], layout->activeTable ? 0x80 | layout->activeTable : 0);
    }
    put16(&boot[510], 0xAA55);
}

static unsigned int addFATEntry(unsigned char *folder, unsigned int index, const char *shortName, unsigned char attributes, unsigned int cluster, uint32_t size) {
    unsigned char *entry = &folder[index * 32];

    memset(entry, 0, 32);
    memcpy(entry, shortName, 11);
    entry[11] = attributes;
    put16(&entry[20], fat.layout->bits == 32 ? cluster >> 16 : 0x7777); // Something else on FAT12 and FAT16
    put16(&entry[26], cluster);
    put32(&entry[28], size);
    return index + 1;
}

static unsigned int addLongName(unsigned char *folder, unsigned int index, const char *longName, const char *shortName) {
    static const unsigned char offsets[] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};
    const unsigned int         length = strlen(longName), parts = (length + 12) / 13;
    unsigned char              sum = 0;

    for (int i = 0; i < 11; i++) {
        sum = (sum >> 1) + (sum << 7) + (unsigned char)shortName[i];
    }
    for (unsigned int part = parts; part > 0; part--, index++) {
        unsigned char *entry = &folder[index * 32];

        memset(entry, 0, 32);
        entry[0]  = part | (part == parts ? 0x40 : 0);
        entry[11] = 0x0F;
        entry[13] = sum;
        for (unsigned int i = 0; i < 13; i++) {
            const unsigned int position  = (part - 1) * 13 + i;
            const unsigned int character = position < length ? (unsigned char)longName[position] : position == length ? 0
                                                                                                                      : 0xFFFF;
            put16(&entry[offsets[i]], character == '#' ? 0x20AC : character); // Not in Latin-1
        }
    }
    return index;
}

#define FOLDER_ENTRIES 300 // Several clusters

static void fillFAT(void) {
    static unsigned char folder[(FOLDER_ENTRIES + 20) * 32], root[64 * 32];
    static char          longName[256];
    const unsigned int   file  = storeData(script, sizeof(script) - 1);
    unsigned int         index = 0, cluster;
    char                 name[12];

    memset(folder, 0, sizeof(folder));
    memset(root, 0, sizeof(root));

    index = addFATEntry(folder, index, ".          ", 0x10, 9, 0);
    index = addFATEntry(folder, index, "..         ", 0x10, 0, 0);
    for (int i = 0; i < FOLDER_ENTRIES; i++) {
        sprintf(name, "FILE%04dBIN", i);
        index = addFATEntry(folder, index, name, 0x20, file, 256 * 1024);
    }
    index                       = addLongName(folder, index, "My script, the last one.script", "MYSCRI~1SCR");
    index                       = addFATEntry(folder, index, "MYSCRI~1SCR", 0x20, file, sizeof(script) - 1);
    cluster                     = storeData(folder, sizeof(folder));

    index                       = addFATEntry(root, 0, "LABEL      ", 0x08, 0, 0);
    index                       = addLongName(root, index, "System Volume Information", "SYSTEM~1   ");
    index                       = addFATEntry(root, index, "SYSTEM~1   ", 0x16, cluster, 0);
    index                       = addFATEntry(root, index, "\xE5"
                                                                                 "LETED BIN",
                                              0x20, file, 256 * 1024);
    index                       = addLongName(root, index, "Left behind.bin", "OTHER   BIN");
    index                       = addFATEntry(root, index, "SHORT   BIN", 0x20, file, 256 * 1024);
    index                       = addFATEntry(root, index, "LOWER   BIN", 0x20, file, 256 * 1024);
    root[(index - 1) * 32 + 12] = 0x18;
    index                       = addFATEntry(root, index, "MIXED   BIN", 0x20, file, 256 * 1024);
    root[(index - 1) * 32 + 12] = 0x08;
    index                       = addFATEntry(root, index, "NOEXT      ", 0x20, file, 256 * 1024);
    index                       = addLongName(root, index, "euro#.bin", "EURO~1  BIN");
    index                       = addFATEntry(root, index, "EURO~1  BIN", 0x20, file, 256 * 1024);
    memset(longName, 'x', 255);
    index = addLongName(root, index, longName, "XXXXXX~1BIN");
    index = addFATEntry(root, index, "XXXXXX~1BIN", 0x20, file, 256 * 1024);
    index = addLongName(root, index, "A folder", "AFOLDE~1   ");
    index = addFATEntry(root, index, "AFOLDE~1   ", 0x10, cluster, 0);

    if (fat.layout->bits == 32) {
        put32(&fat.start[44], storeData(root, sizeof(root)));
    } else {
        memcpy(fat.root, root, sizeof(root));
    }
}

static const DirEntry *findEntry(const DirEntry *entries, int count, const char *name) {
    for (int i = 0; i < count; i++) {
        if (strcmp(entries[i].name, name) == 0) {
            return &entries[i];
        }
    }
    return NULL;
}

static const FATLayout fatLayouts[] = {
    {12,  512,  512, 2,  0, 0},
    {12,  512,  512, 8, 63, 0},
    {16,  512,  512, 1,  0, 0},
    {16,  512,  512, 1, 63, 0},
    {32,  512,  512, 1,  0, 0},
    {32,  512,  512, 4, 64, 1},
    {32, 4096, 4096, 1,  8, 0},
    {12, 4096,  512, 4,  0, 0}, // Copied from another drive
    {32,  512, 4096, 2, 63, 0},
};

static void testFAT(void) {
    static DirEntry  entries[400];
    static FATVolume volume;
    USB_STORAGE_INFO info;
    const DirEntry  *file, *folder;
    DirEntry         other;
    char             cut[DIRENTRY_NAME_MAX + 1];
    int              count;

    startTest("File browser: FAT12, FAT16 and FAT32");
    resetXbox(SYSCON_ID_V1, false);
    for (int i = 0; i < SCRIPT_LINES; i++) {
        sprintf(&script[i * 11], "RUN(%d)\n", 10000 + i);
    }
    memset(cut, 'x', DIRENTRY_NAME_MAX);
    cut[DIRENTRY_NAME_MAX] = '\0';

    for (int i = 0; i < sizeof(fatLayouts) / sizeof(fatLayouts[0]); i++) {
        formatFAT(&fatLayouts[i]);
        fillFAT();
        plug(0);

        lastScriptSize = 0;
        SELECT("usb0:|[A folder]|My script, the last one.script", runScriptFromHDD(NULL));
        CHECK(lastScriptSize == sizeof(script) - 1 && memcmp(lastScript, script, sizeof(script) - 2) == 0);
        CHECK(contains(menusShown, "<usb0:\\>[A folder];") && contains(menusShown, "<usb0:\\A folder>"));

        CHECK(UsbStorageOpen(0, &info) == 0 && FATOpenUSBDrive(0, &info, &volume));
        CHECK(volume.entryBits == fatLayouts[i].bits && volume.clusterSize == fat.clusterSize && volume.clusterCount == fat.clusterCount);
        count = FATReadDir(&volume, &volume.root, entries, 400);
        CHECK(count == 7 && findEntry(entries, count, "SHORT.BIN") && findEntry(entries, count, "lower.bin") && findEntry(entries, count, "mixed.BIN"));
        CHECK(findEntry(entries, count, "NOEXT") && findEntry(entries, count, "euro?.bin") && findEntry(entries, count, cut));
        CHECK(FATReadDir(&volume, &volume.root, entries, 3) == 3);
        count  = FATReadDir(&volume, &volume.root, entries, 400);
        folder = findEntry(entries, count, "A folder");
        CHECK(folder != NULL && folder->isDirectory && folder->size == 0);
        if (folder == NULL) {
            continue;
        }

        count = FATReadDir(&volume, folder, entries, 400);
        file  = findEntry(entries, count, "My script, the last one.script");
        CHECK(count == FOLDER_ENTRIES + 1 && file == &entries[count - 1]);
        if (file == NULL) {
            continue;
        }

        // Neither more nor less than asked for
        for (unsigned int size = 0; size < sizeof(script); size += 997) {
            other      = *file;
            other.size = size;
            memset(data, 0xEE, sizeof(data));
            CHECK(FATReadFile(&volume, &other, data) && memcmp(data, script, size) == 0 && data[size] == 0xEE);
        }

        // Longer than its chain
        other      = *file;
        other.size = (sizeof(script) / fat.clusterSize + 1) * fat.clusterSize + 1;
        CHECK(FATReadFile(&volume, &other, data) == false);
        other.size  = 1;
        other.start = 0;
        CHECK(FATReadFile(&volume, &other, data) == false);
        other.start = fat.clusterCount + 2;
        CHECK(FATReadFile(&volume, &other, data) == false && FATReadDir(&volume, &other, entries, 400) == -1);
        other.start = fat.clusterCount + 1; // The last one
        CHECK(FATReadFile(&volume, &other, data));
        CHECK(drive.commands[0x2A] == 0);

        // Another drive in the same place
        unplug(0);
        plug(0);
        CHECK(FATReadDir(&volume, &volume.root, entries, 400) == -1 && FATReadFile(&volume, &other, data) == false);
        unplug(0);
    }
}

static void testDamagedFAT(void) {
    static DirEntry  entries[10];
    static FATVolume volume;
    USB_STORAGE_INFO info;
    DirEntry         loop = {.isDirectory = true};
    unsigned int     seed = 1;

    startTest("File browser: damaged FAT drives");
    formatFAT(&fatLayouts[4]);
    fillFAT();
    plug(0);
    CHECK(UsbStorageOpen(0, &info) == 0 && FATOpenUSBDrive(0, &info, &volume));

    // A folder without an end, in a chain without an end
    loop.start = fat.used + 1;
    for (int i = 0; i < 16; i++) {
        addFATEntry(fatCluster(loop.start), i, "HIDDEN     ", 0x02, 0, 0);
    }
    setTableEntry(loop.start, loop.start);
    volume.cacheOffset = 0xFFFFFFFF;
    CHECK(FATReadDir(&volume, &loop, entries, 10) == 0);

    // The table can't be read
    drive.badSector    = (fat.tables - drive.disk) / 512;
    volume.cacheOffset = 0xFFFFFFFF;
    CHECK(FATReadDir(&volume, &loop, entries, 10) == -1);
    drive.badSector = 0xFFFFFFFF;

    // Other file systems have an empty or an invalid boot sector
    SELECT("usb0:", runScriptFromHDD(NULL));
    CHECK(contains(menusShown, "<usb0:\\>"));
    memset(&fat.start[11], 0, 53);
    memcpy(&fat.start[3], "EXFAT   ", 8);
    SELECT("usb0:", runScriptFromHDD(NULL));
    CHECK(contains(screen, "exFAT and NTFS aren't supported"));
    unplug(0);

    // Anything can be in there. It has to stop, without going past the end of anything.
    for (int i = 0; i < 3000; i++) {
        const FATLayout *layout = &fatLayouts[i % (sizeof(fatLayouts) / sizeof(fatLayouts[0]))];

        if (i % 100 < sizeof(fatLayouts) / sizeof(fatLayouts[0])) {
            if (UsbStorageIsAttached(0)) {
                unplug(0);
            }
            formatFAT(layout);
            fillFAT();
            plug(0);
            CHECK(UsbStorageOpen(0, &info) == 0);
        }
        for (int j = 0; j < 3; j++) {
            seed                                                                                          = seed * 1103515245 + 12345;
            fat.start[j == 0 ? 11 + (seed >> 16) % 37 : (seed >> 8) % (fat.clusters + 65536 - fat.start)] = seed >> 24;
        }
        if (FATOpenUSBDrive(0, &info, &volume)) {
            const int count = FATReadDir(&volume, &volume.root, entries, 10);

            for (int j = 0; j < count; j++) {
                CHECK(strlen(entries[j].name) <= DIRENTRY_NAME_MAX);
                if (entries[j].size <= sizeof(data)) {
                    FATReadFile(&volume, &entries[j], data);
                }
            }
        }
    }
    unplug(0);
}

void testUsbStorage(void) {
    UsbStorageInit();
    testUse();
    testRefusals();
    testFaults();
    testMemoryUnit();
    testPlugging();
    testBrowser();
    testFAT();
    testDamagedFAT();
    UsbStorageRemove();
    CHECK(!isLocked);
}
