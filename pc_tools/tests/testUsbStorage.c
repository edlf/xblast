#include "drivers/usb/usb_wrapper.h"
#include "drivers/usb/sys/usbstorage.h"
#include "BootFATX.h"
#include "EepromEditMenuActions.h"
#include "FlashMenuActions.h"
#include "XBlastScriptMenuActions.h"
#include "fakes.h"
#include "host.h"
#include "lpcmod_v1.h"
#include "tests.h"

// A drive that follows the bulk-only protocol and complains if the driver doesn't.

#define SECTOR_COUNT 1000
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
    unsigned char disk[SECTOR_COUNT * 512];

    // What the driver did
    unsigned int  transfers;
    unsigned int  resets;
    unsigned int  flushes;
    unsigned int  longest;
    unsigned int  commands[256];
} drive;

static struct usb_driver            *driver;
static struct usb_device             device;
static struct usb_interface          interfaces[USB_STORAGE_MAX_DRIVES + 1];
static struct usb_host_interface     setting;
static struct usb_host_endpoint      endpoints[2];
static bool                          isLocked, isStopped;
static unsigned int                  now;
static unsigned char                 data[SECTOR_COUNT * 512], expected[SECTOR_COUNT * 512];

// What the driver uses

int usb_register(struct usb_driver *newDriver) {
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
    for (int i = 0; i < sizeof(drive.disk); i++) {
        drive.disk[i] = i ^ (i >> 8) ^ (i >> 16);
    }
    memcpy(expected, drive.disk, sizeof(expected));

    memset(&setting, 0, sizeof(setting));
    memset(endpoints, 0, sizeof(endpoints));
    setting.endpoint                 = endpoints;
    setting.desc.bNumEndpoints       = 2;
    setting.desc.bInterfaceNumber    = 3;
    setting.desc.bInterfaceSubClass  = subClass;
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

    drive.type = 5; // CD-ROM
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
    drive.lastSector = sizeof(drive.disk) / 4096 - 1;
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

    CHECK(hostReadDisk(start, drive.disk, sizeof(drive.disk)));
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
        drive.lastSector = sizeof(drive.disk) / drive.sectorSize - 1;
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
    CHECK(contains(screen, "isn't formatted as FATX"));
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

void testUsbStorage(void) {
    UsbStorageInit();
    testUse();
    testRefusals();
    testFaults();
    testMemoryUnit();
    testPlugging();
    testBrowser();
    UsbStorageRemove();
    CHECK(!isLocked);
}
