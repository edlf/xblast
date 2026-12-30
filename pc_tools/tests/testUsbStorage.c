// SPDX-License-Identifier: GPL-2.0-or-later

#include "BootEEPROM.h"
#include "BootFAT.h"
#include "BootFATX.h"
#include "BootIde.h"
#include "EepromEditMenuActions.h"
#include "FlashMenuActions.h"
#include "ModchipRegisters.h"
#include "ToolsMenuActions.h"
#include "XBlastScriptMenuActions.h"
#include "drivers/usb/core/usb.h"
#include "drivers/usb/sys/BootUSB.h"
#include "drivers/usb/sys/usbstorage.h"
#include "fakes.h"
#include "host.h"
#include "tests.h"
#include "xblast/menu/misc/DumpFile.h"
#include "xblast/menu/misc/FileExplorer.h"
#include <stdlib.h>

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

#define NO_SECTOR 0xFFFFFFFFFFFFFFFFULL

static struct {
    bool     unplugged;
    uint32_t sectorSize;
    uint64_t lastSector;
    uint64_t gapStart, gapLength; // Sectors that aren't in disk. They're empty, and lose what's written.
    bool     noLongCommands;
    uint8_t  type;
    bool     noInquiry;
    bool     noFlush;
    bool     writeProtected;
    bool     noMedium;
    int      notReady;   // For that many commands
    uint32_t attentions; // One hex digit each: 8 = medium changed, 9 = reset
    uint64_t badSector;
    uint32_t unplugAfter; // That many transfers, 0 = never

    Fault    fault;
    int      faultCount;

    Phase    phase;
    bool     halted[2]; // Out, in
    uint32_t tag;
    uint32_t wanted;
    bool     isIn;
    uint8_t  status;
    uint8_t  sense[2];
    uint8_t  reply[65536];
    uint32_t replyLength;
    uint8_t* writeTo;
    uint8_t  disk[DISK_SIZE]; // Only the first SECTOR_COUNT are used, except for FAT

    // What the driver did
    uint32_t transfers;
    uint32_t resets;
    uint32_t flushes;
    uint32_t longest;
    uint32_t commands[256];
    uint32_t writes;
    uint32_t gapUses;
} drive;

static struct usb_driver*             driver;
static struct usb_device              device;
static struct usb_interface           interfaces[USB_STORAGE_MAX_DRIVES + 1];
static struct usb_host_interface      setting;
static struct usb_endpoint_descriptor endpoints[2];
static bool                           isLocked, isStopped;
static uint8_t                        data[SECTOR_COUNT * 512], expected[SECTOR_COUNT * 512];

// What the driver uses

void                                  usb_register(struct usb_driver* newDriver) {
    driver = newDriver;
}

bool USBLock(uint8_t* mask) {
    if (isLocked || isStopped) {
        return false;
    }
    isLocked = true;
    *mask    = 0x5A;
    return true;
}

void USBUnlock(uint8_t mask) {
    CHECK(isLocked && mask == 0x5A);
    isLocked = false;
}

void usb_wait(int ms, const int* done) {
    CHECK(done == NULL);
    fakeTime += ms;
}

static bool hasFault(Fault fault) {
    if (drive.fault != fault || drive.faultCount == 0) {
        return false;
    }
    drive.faultCount--;
    return true;
}

static void fail(uint8_t key, uint8_t code) {
    drive.status      = 1;
    drive.sense[0]    = key;
    drive.sense[1]    = code;
    drive.replyLength = 0;
}

static void putBE32(uint8_t* to, uint32_t value) {
    for (int i = 0; i < 4; i++) {
        to[i] = value >> (24 - i * 8);
    }
}

static uint64_t getBE(const uint8_t* from, int bytes) {
    uint64_t value = 0;

    while (bytes-- > 0) {
        value = value << 8 | *from++;
    }
    return value;
}

// Where a sector of the drive is, or NULL if it's in the gap
static uint8_t* diskAt(uint64_t sector) {
    if (sector >= drive.gapStart + drive.gapLength) {
        sector -= drive.gapLength;
    } else if (sector >= drive.gapStart) {
        return NULL;
    }
    return &drive.disk[sector * drive.sectorSize];
}

static uint64_t sectorOf(const uint8_t* where) {
    const uint64_t sector = (where - drive.disk) / drive.sectorSize;
    return sector >= drive.gapStart ? sector + drive.gapLength : sector;
}

static void execute(const uint8_t* command) {
    const bool     isLong  = command[0] >= 0x80;
    const bool     isWrite = command[0] == 0x2A || command[0] == 0x8A;
    const uint64_t sector  = isLong ? getBE(&command[2], 8) : getBE(&command[2], 4);
    const uint32_t length  = (isLong ? getBE(&command[10], 4) : getBE(&command[7], 2)) * drive.sectorSize;
    bool           isInGap;

    drive.commands[command[0]]++;
    drive.writes += isWrite;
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

    if (isLong && drive.noLongCommands) {
        fail(5, 0x20);
        return;
    }

    switch (command[0]) {
    case 0x00:
        break;
    case 0x25:
        putBE32(&drive.reply[0], drive.lastSector < 0xFFFFFFFF ? drive.lastSector : 0xFFFFFFFF);
        putBE32(&drive.reply[4], drive.sectorSize);
        drive.replyLength = 8;
        break;
    case 0x9E:
        CHECK((command[1] & 0x1F) == 0x10 && getBE(&command[10], 4) == drive.wanted && drive.wanted == 32);
        CHECK(drive.lastSector >= 0xFFFFFFFF);
        putBE32(&drive.reply[0], drive.lastSector >> 32);
        putBE32(&drive.reply[4], drive.lastSector);
        putBE32(&drive.reply[8], drive.sectorSize);
        drive.replyLength = 32;
        break;
    case 0x88:
    case 0x8A:
        CHECK(sector + length / drive.sectorSize > 0x100000000ULL); // Not needed before
        // Fall through
    case 0x28:
    case 0x2A:
        CHECK(length != 0 && length == drive.wanted && length <= sizeof(drive.reply));
        CHECK(sector + length / drive.sectorSize - 1 <= drive.lastSector);
        isInGap = drive.gapLength != 0 && sector < drive.gapStart + drive.gapLength && sector + length / drive.sectorSize > drive.gapStart;
        CHECK(isInGap || diskAt(sector) + length <= drive.disk + sizeof(drive.disk));
        drive.gapUses += isInGap;
        if (length > drive.longest) {
            drive.longest = length;
        }
        if (drive.badSector >= sector && drive.badSector < sector + length / drive.sectorSize) {
            fail(3, 0x11);
        } else if (isWrite) {
            drive.writeTo = isInGap ? NULL : diskAt(sector);
            if (drive.writeProtected) {
                fail(7, 0x27);
            }
        } else {
            if (isInGap) {
                memset(drive.reply, 0, length);
            } else {
                memcpy(drive.reply, diskAt(sector), length);
            }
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

static int transferCommand(const uint8_t* command, int length) {
    uint32_t signature;

    memcpy(&signature, command, 4);
    CHECK(length == 31 && signature == 0x43425355);
    CHECK(command[13] == 0 && command[14] >= 6 && command[14] <= 16 && (command[15] < 0x80 || command[14] == 16));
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

static int transferStatus(uint8_t* status, int length, int* actual) {
    uint32_t signature = 0x53425355, tag = drive.tag, residue = 0;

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

int usb_bulk_msg(struct usb_device* dev, uint32_t pipe, void* buffer, int length, int* actual, int timeout) {
    const bool in = usb_pipein(pipe) != 0;

    drive.transfers++;
    CHECK(isLocked && dev == &device && timeout > 0);
    CHECK(usb_pipebulk(pipe) && usb_pipeendpoint(pipe) == (in ? EP_IN : EP_OUT));
    *actual = 0;
    if (drive.unplugAfter != 0 && --drive.unplugAfter == 0) {
        drive.unplugged = true;
    }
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
            if (drive.writeTo != NULL) {
                memcpy(drive.writeTo, buffer, length);
            }
        }
        return 0;
    case PHASE_STATUS:
        CHECK(in);
        return transferStatus(buffer, length, actual);
    default:
        return stall(in);
    }
}

int usb_clear_halt(struct usb_device* dev, int pipe) {
    if (drive.unplugged) {
        return -ETIMEDOUT;
    }
    drive.halted[usb_pipein(pipe) != 0] = false;
    return 0;
}

int usb_control_msg(struct usb_device* dev, uint32_t pipe, uint8_t request, uint8_t type, uint16_t value, uint16_t index, void* buffer, uint16_t size, int timeout) {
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
    interfaces[i].usb_dev    = &device;
    return driver->probe(&interfaces[i], driver->id_table);
}

static void unplug(int i) {
    driver->disconnect(&interfaces[i]);
}

static void newDrive(uint8_t subClass) {
    memset(&drive, 0, sizeof(drive));
    drive.sectorSize = 512;
    drive.lastSector = SECTOR_COUNT - 1;
    drive.badSector  = NO_SECTOR;
    for (int i = 0; i < sizeof(expected); i++) {
        drive.disk[i] = i ^ (i >> 8) ^ (i >> 16);
    }
    memcpy(expected, drive.disk, sizeof(expected));

    memset(&setting, 0, sizeof(setting));
    memset(endpoints, 0, sizeof(endpoints));
    setting.endpoint                = endpoints;
    setting.desc.bNumEndpoints      = 2;
    setting.desc.bInterfaceNumber   = 3;
    setting.desc.bInterfaceSubClass = subClass;
    endpoints[0].bEndpointAddress   = 0x80 | EP_IN;
    endpoints[0].bmAttributes       = USB_ENDPOINT_XFER_BULK;
    endpoints[1].bEndpointAddress   = EP_OUT;
    endpoints[1].bmAttributes       = USB_ENDPOINT_XFER_BULK;
}

static int readSectors(uint64_t sector, uint32_t count, void* buffer) {
    return UsbStorageReadBytes(0, sector * drive.sectorSize, count * drive.sectorSize, buffer);
}

static int writeSectors(uint64_t sector, uint32_t count, const void* buffer) {
    return UsbStorageWriteBytes(0, sector * drive.sectorSize, count * drive.sectorSize, buffer);
}

// The whole file
static bool readFile(FATVolume* volume, const DirEntry* file, uint8_t* buffer) {
    FilePosition position = {0};

    return FATReadNext(volume, file, &position, buffer, file->size);
}

static bool canRead(uint32_t sector, uint32_t count) {
    memset(data, 0xEE, sizeof(data));
    return readSectors(sector, count, data) == 0 &&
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
    CHECK(readSectors(0, 1, data) == -ESTALE);
    CHECK(UsbStorageOpen(0, &info) == 0);
    CHECK(info.sectorSize == 512 && info.sectorCount == SECTOR_COUNT && !info.isMemoryUnit);
    CHECK(strcmp(info.name, "ACME Stick? 2000") == 0);

    CHECK(canRead(0, 1));
    CHECK(canRead(7, 129));
    CHECK(canRead(0, SECTOR_COUNT));
    CHECK(drive.longest == 65536);
    CHECK(readSectors(SECTOR_COUNT - 1, 2, data) == -EINVAL);
    CHECK(readSectors(SECTOR_COUNT + 1, 1, data) == -EINVAL);
    CHECK(readSectors(1, 0xFFFFFFFF, data) == -EINVAL);

    memset(&expected[100 * 512], 0x77, 300 * 512);
    CHECK(writeSectors(100, 300, &expected[100 * 512]) == 0);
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

    // Only what's asked for changes
    memset(data, 0x33, sizeof(data));
    memset(&expected[1000], 0x33, 5000);
    CHECK(UsbStorageWriteBytes(0, 1000, 5000, data) == 0 && memcmp(drive.disk, expected, sizeof(expected)) == 0);
    memset(&expected[8193], 0x33, 1);
    CHECK(UsbStorageWriteBytes(0, 8193, 1, data) == 0 && memcmp(drive.disk, expected, sizeof(expected)) == 0);
    CHECK(UsbStorageWriteBytes(0, sizeof(expected) - 1, 2, data) == -EINVAL && memcmp(drive.disk, expected, sizeof(expected)) == 0);

    isStopped = true;
    CHECK(readSectors(0, 1, data) == -EBUSY);
    isStopped = false;
    unplug(0);
    CHECK(!UsbStorageIsAttached(0) && readSectors(0, 1, data) == -ENODEV);
}

static void testBigDrives(void) {
    static const uint32_t sizes[] = {512, 4096};
    USB_STORAGE_INFO      info;

    startTest("USB storage: more than 32 bits of sectors");
    for (int i = 0; i < 2; i++) {
        const uint32_t size  = sizes[i];
        const uint64_t limit = 0x100000000ULL, first = limit - 40; // Of the ones after the gap
        uint32_t       count;

        newDrive(6);
        drive.sectorSize = size;
        drive.gapStart   = 10;
        drive.gapLength  = first - 10;
        count            = sizeof(expected) / size - 10;
        drive.lastSector = first + count - 1;
        plug(0);
        CHECK(UsbStorageOpen(0, &info) == 0 && info.sectorCount == first + count && info.sectorSize == size);

        // Only what's past the limit needs the other commands.
        CHECK(readSectors(first, 40, data) == 0 && memcmp(data, &expected[10 * size], 40 * size) == 0);
        CHECK(drive.commands[0x28] != 0 && drive.commands[0x88] == 0);
        CHECK(readSectors(limit - 1, 1, data) == 0 && drive.commands[0x88] == 0);
        CHECK(readSectors(limit, 1, data) == 0 && drive.commands[0x88] == 1 && memcmp(data, &expected[50 * size], size) == 0);
        CHECK(readSectors(limit - 1, 2, data) == 0 && drive.commands[0x88] == 2 && memcmp(data, &expected[49 * size], 2 * size) == 0);
        CHECK(readSectors(first, count, data) == 0 && memcmp(data, &expected[10 * size], count * size) == 0);
        CHECK(readSectors(2, 5, data) == 0 && memcmp(data, &expected[2 * size], 5 * size) == 0);

        memset(data, 0x55, sizeof(data));
        memset(&expected[45 * size], 0x55, 20 * size);
        CHECK(writeSectors(first + 35, 20, data) == 0);
        memset(&expected[70 * size + 100], 0x55, 2 * size);
        CHECK(UsbStorageWriteBytes(0, (first + 60) * size + 100, 2 * size, data) == 0);
        CHECK(memcmp(drive.disk, expected, sizeof(expected)) == 0);
        CHECK(UsbStorageReadBytes(0, limit * size - 3, 7, data) == 0 && memcmp(data, &expected[50 * size - 3], 7) == 0);

        CHECK(readSectors(first + count, 1, data) == -EINVAL && readSectors(first + count - 1, 2, data) == -EINVAL);
        CHECK(readSectors(NO_SECTOR, 1, data) == -EINVAL && readSectors(NO_SECTOR, 2, data) == -EINVAL);
        CHECK(UsbStorageWriteBytes(0, info.sectorCount * size - 1, 2, data) == -EINVAL && UsbStorageReadBytes(0, NO_SECTOR, 2, data) == -EINVAL);
        CHECK(memcmp(drive.disk, expected, sizeof(expected)) == 0 && drive.gapUses == 0);
        unplug(0);
    }

    // Nothing that a memory unit may not know
    newDrive(0x42);
    drive.sectorSize = 4096;
    drive.lastSector = 0xFFFFFFFF;
    plug(0);
    CHECK(UsbStorageOpen(0, &info) == -EOPNOTSUPP && drive.commands[0x9E] == 0);
    unplug(0);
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
    CHECK(writeSectors(0, 1, data) == -EROFS);
    drive.badSector = 200;
    CHECK(readSectors(150, 100, data) == -EIO);
    CHECK(canRead(300, 10));

    // A reset doesn't matter, but another card isn't the one that was opened
    drive.attentions = 0x9;
    CHECK(canRead(0, 10));
    drive.attentions = 0x8;
    CHECK(readSectors(0, 10, data) == -ESTALE);
    CHECK(readSectors(0, 10, data) == -ESTALE);
    CHECK(writeSectors(0, 10, data) == -ESTALE);
    CHECK(UsbStorageOpen(0, &info) == 0 && canRead(0, 10));

    drive.notReady = 1000000;
    CHECK(UsbStorageOpen(0, &info) == -EBUSY);
    drive.notReady = 0;

    drive.type     = 5; // CD-ROM
    CHECK(UsbStorageOpen(0, &info) == -EOPNOTSUPP && readSectors(0, 1, data) == -ESTALE);
    drive.type       = 0;
    drive.sectorSize = 520;
    CHECK(UsbStorageOpen(0, &info) == -EOPNOTSUPP);
    drive.sectorSize     = 512;
    drive.lastSector     = 0xFFFFFFFF;
    drive.noLongCommands = true;
    CHECK(UsbStorageOpen(0, &info) == -EOPNOTSUPP && drive.commands[0x9E] == 1);
    drive.noLongCommands = false;
    drive.lastSector     = 1ULL << 48;
    CHECK(UsbStorageOpen(0, &info) == -EOPNOTSUPP);
    drive.lastSector = NO_SECTOR;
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
            CHECK(writeSectors(0, 10, expected) == -EIO);
        } else {
            CHECK(canRead(10, 200));
        }
        CHECK(drive.faultCount == 0 && drive.resets == needsReset);

        // It has to end if the drive keeps doing it
        drive.faultCount = 1000;
        CHECK(readSectors(0, 1, data) == -EIO);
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
    CHECK(readSectors(0, 1, data) == -ENODEV);
    drive.transfers = 0;
    CHECK(readSectors(0, 1, data) == -ENODEV && UsbStorageOpen(0, &info) == -ENODEV);
    CHECK(drive.transfers == 0); // Each one could take many seconds
    unplug(0);
    drive.unplugged = false;
    plug(0);
    CHECK(readSectors(0, 1, data) == -ESTALE);
    CHECK(UsbStorageOpen(0, &info) == 0 && canRead(0, 10));
    unplug(0);
}

static void testMemoryUnit(void) {
    USB_STORAGE_INFO info;
    uint32_t         total = 0;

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
    CHECK(writeSectors(5, 20, &expected[5 * 4096]) == 0);
    CHECK(memcmp(drive.disk, expected, sizeof(expected)) == 0);
    CHECK(UsbStorageFlush(0) == 0);
    drive.badSector = 1;
    CHECK(readSectors(0, 4, data) == -EIO);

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

    endpoints[1].bmAttributes = USB_ENDPOINT_XFER_INT;
    CHECK(plug(0) < 0 && !UsbStorageIsAttached(0));
}

#define SCRIPT_LINES 4000 // Several clusters

static char script[SCRIPT_LINES * 11 + 1];

// Made on the HDD, as nothing is written to USB drives
static void putFilesOnDrive(uint32_t clusterSize) {
    const uint64_t   start  = (uint64_t)SECTOR_CACHE1 * 512;
    PARTITIONHEADER* header = (PARTITIONHEADER*)data;
    FATXPartition*   partition;
    int              folder;

    resetXbox(MODCHIP_ID_V1, false);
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
    CHECK(FATXWriteFile(partition, folder, "usb.script", (uint8_t*)script, SCRIPT_LINES * 11));
    CloseFATXPartition(partition);

    CHECK(hostReadDisk(start, drive.disk, sizeof(expected)));
    header = (PARTITIONHEADER*)drive.disk;
    CHECK(header->clusterSize == 32);
    header->clusterSize = clusterSize;
    formatDisk();
}

static void testBrowser(void) {
    static const struct {
        uint8_t  subClass;
        uint32_t sectorSize;
        uint32_t clusterSize;
    } drives[] = {
        {   6,  512, 32},
        {   6,  512,  4}, // Copy of a memory unit
        {0x42, 4096,  4},
        {0x42,  512, 32},
    };
    USB_STORAGE_INFO info;
    FATXPartition*   partition;

    startTest("File browser: USB drives");
    for (int i = 0; i < sizeof(drives) / sizeof(drives[0]); i++) {
        const bool isMemoryUnit = drives[i].subClass == 0x42;

        newDrive(drives[i].subClass);
        putFilesOnDrive(drives[i].clusterSize);
        drive.sectorSize = drives[i].sectorSize;
        drive.lastSector = sizeof(expected) / drive.sectorSize - 1;
        plug(0);
        SELECT(isMemoryUnit ? "usb0: Xbox Memory Unit|[XBlast]|[files]|usb.script" : "usb0:|[XBlast]|[files]|usb.script", runScriptFromHDD(NULL));
        CHECK(lastScriptSize == SCRIPT_LINES * 11 && memcmp(lastScript, script, SCRIPT_LINES * 11 - 1) == 0);
        CHECK(contains(menusShown, isMemoryUnit ? "<Select drive>C:;E:;usb0: Xbox Memory Unit;<usb0:\\>[XBlast];<usb0:\\XBlast>[files];" : "<Select drive>C:;E:;usb0:;<usb0:\\>[XBlast];<usb0:\\XBlast>[files];"));
        CHECK(drive.writes == 0);

        CHECK(UsbStorageOpen(0, &info) == 0);
        partition = FATXOpenUSBDrive(0, &info);
        CHECK(partition != NULL && partition->isReadOnly == (i == 1));
        SELECT(isMemoryUnit ? "usb0: Xbox Memory Unit|Save in \\XBlast\\eeproms" : "usb0:|Save in \\XBlast\\eeproms", dumpEEPROM(NULL));
        CHECK(contains(menusShown, isMemoryUnit ? "<Save to>C:;E:;usb0: Xbox Memory Unit;" : "<Save to>C:;E:;usb0:;"));
        if (i == 1) { // Its cluster size is a guess
            CHECK(contains(screen, "Unable to write to \"usb0:\\XBlast\\eeproms\"") && drive.writes == 0);
        } else {
            FATXFILEINFO file;

            CHECK(contains(screen, "Saved to \"usb0:\\XBlast\\eeproms\\eeprom_1.bin\" (256 bytes)"));
            SELECT(isMemoryUnit ? "usb0: Xbox Memory Unit|Save in \\XBlast\\eeproms" : "usb0:|Save in \\XBlast\\eeproms", dumpEEPROM(NULL));
            CHECK(contains(screen, "eeprom_2.bin"));
            CHECK(LoadFATXFile(partition, "\\XBlast\\eeproms\\eeprom_2.bin", &file) && file.fileSize == 256 && memcmp(file.buffer, &origEeprom, 256) == 0);
            free(file.buffer);
            SELECT(isMemoryUnit ? "usb0: Xbox Memory Unit|[XBlast]|[files]|usb.script" : "usb0:|[XBlast]|[files]|usb.script", runScriptFromHDD(NULL));
            CHECK(memcmp(lastScript, script, SCRIPT_LINES * 11 - 1) == 0);
            CHECK(UsbStorageOpen(0, &info) == 0);
        }

        // Another drive in the same place can have other files
        unplug(0);
        plug(0);
        CHECK(FATXReadDir(partition, FATX_ROOT_FAT_CLUSTER, (DirEntry*)data, 1) == -1);
        unplug(0);
        CHECK(FATXReadDir(partition, FATX_ROOT_FAT_CLUSTER, (DirEntry*)data, 1) == -1);
        CloseFATXPartition(partition);
    }

    // The names tell which is which
    newDrive(6);
    strcpy(device.name, "Cruzer Blade (SanDisk)");
    plug(0);
    saveDump("eeproms", "eeprom", expected, 256);
    CHECK(contains(menusShown, ";usb0: Cruzer Blade (SanDisk);"));
    CHECK(strcmp(UsbStorageGetName(0), "Cruzer Blade (SanDisk)") == 0 && UsbStorageGetName(1)[0] == '\0');
    memset(device.name, 'M', sizeof(device.name) - 1); // Too long for the screen
    device.name[3] = '\2';
    clearScreen();
    saveDump("eeproms", "eeprom", expected, 256);
    CHECK(contains(menusShown, ";usb0: MMM?M") && contains(menusShown, "M...M"));
    unplug(0);
    newDrive(0x42);
    plug(0);
    clearScreen();
    saveDump("eeproms", "eeprom", expected, 256);
    CHECK(contains(menusShown, ";usb0: Xbox Memory Unit;"));
    unplug(0);
    device.name[0] = '\0';
    newDrive(6);
    putFilesOnDrive(32);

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
    CHECK(contains(screen, "No readable FAT, exFAT or FATX"));
    drive.noMedium = true;
    SELECT("usb0:", restoreEEPROMFromFile(NULL));
    CHECK(contains(screen, "no card"));
    drive.unplugged = true;
    SELECT("usb0:", runScriptFromHDD(NULL));
    CHECK(contains(screen, "isn't connected"));

    driveInfo[0].exists = false;
    SELECT("", runScriptFromHDD(NULL));
    CHECK(contains(menusShown, "<Select drive>usb0:;") && contains(menusShown, "C:") == false);
    unplug(0);
    SELECT("", runScriptFromHDD(NULL));
    CHECK(contains(menusShown, "<Select drive>No drive connected;"));
}

// A small FAT formatter. Files are scattered: each cluster is followed by the one before it, then every other run by the next.

#define EXFAT 64

typedef struct {
    int      bits; // Or EXFAT
    uint32_t driveSectorSize;
    uint32_t sectorSize;
    uint32_t sectorsPerCluster;
    uint32_t partition; // Its first sector, 0 without a partition table
    uint32_t activeTable;
    bool     hasGPT;
    uint64_t gap; // Sectors before the partition, on top of the others
} FATLayout;

static struct {
    const FATLayout* layout;
    uint8_t *        start, *tables, *root, *clusters;
    uint32_t         clusterSize, clusterCount, tableSize;
    uint32_t         used; // Last cluster in use
    uint32_t         size; // Of the volume, in bytes
} fat;

static void put16(uint8_t* where, uint32_t value) {
    where[0] = value;
    where[1] = value >> 8;
}

static void put32(uint8_t* where, uint32_t value) {
    put16(where, value);
    put16(&where[2], value >> 16);
}

static void setTableEntry(uint32_t cluster, uint32_t value) {
    uint8_t* table = &fat.tables[fat.layout->activeTable * fat.tableSize];

    if (fat.layout->bits == EXFAT) {
        put32(&table[cluster * 4], value == 0x0FFFFFFF ? 0xFFFFFFFF : value);
        fat.clusters[(cluster - 2) / 8] |= 1 << (cluster - 2) % 8; // The bitmap comes first
    } else if (fat.layout->bits == 32) {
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

static void put64(uint8_t* where, uint64_t value) {
    put32(where, value);
    put32(&where[4], value >> 32);
}

static uint8_t* fatCluster(uint32_t cluster) {
    return &fat.clusters[(cluster - 2) * fat.clusterSize];
}

// Clusters come in groups of 4, used in this order: 2 3 1 0. Some follow each other, some don't.
static uint32_t pickCluster(uint32_t index) {
    static const uint32_t order[] = {2, 3, 1, 0};
    return (index & ~3) + order[index & 3];
}

static uint32_t storeData(const void* source, uint32_t size) {
    const uint32_t count = (size + fat.clusterSize - 1) / fat.clusterSize;
    const uint32_t base  = fat.used + 1;

    for (uint32_t i = 0; i < count; i++) {
        const uint32_t cluster = base + pickCluster(i);

        memcpy(fatCluster(cluster), (const char*)source + i * fat.clusterSize, i == count - 1 ? size - i * fat.clusterSize : fat.clusterSize);
        setTableEntry(cluster, i == count - 1 ? 0x0FFFFFFF : base + pickCluster(i + 1));
    }
    fat.used += (count + 3) & ~3;
    CHECK(fat.used < fat.clusterCount);
    return base + pickCluster(0);
}

static uint32_t log2Of(uint32_t value) {
    uint32_t result = 0;

    while (value > 1) {
        value >>= 1;
        result++;
    }
    return result;
}

static void formatExFAT(uint32_t size) {
    const uint32_t sectorSize = fat.layout->sectorSize;
    uint8_t*       boot       = fat.start;

    fat.tables                = &boot[24 * sectorSize];
    fat.tableSize             = (size / fat.clusterSize * 4 / sectorSize + 1) * sectorSize;
    fat.clusters              = &fat.tables[fat.tableSize];
    fat.clusterCount          = (size - (fat.clusters - boot)) / fat.clusterSize;

    memcpy(&boot[3], "EXFAT   ", 8);
    put32(&boot[72], size / sectorSize);
    put32(&boot[80], 24);
    put32(&boot[84], fat.tableSize / sectorSize);
    put32(&boot[88], (fat.clusters - boot) / sectorSize);
    put32(&boot[92], fat.clusterCount);
    put16(&boot[104], 0x100);
    boot[108] = log2Of(sectorSize);
    boot[109] = log2Of(fat.layout->sectorsPerCluster);
    boot[110] = 1;
    put16(&boot[510], 0xAA55);

    put32(&fat.tables[0], 0xFFFFFFF8);
    put32(&fat.tables[4], 0xFFFFFFFF);
    for (uint32_t i = (fat.clusterCount / 8 + fat.clusterSize) / fat.clusterSize; i > 0; i--) {
        setTableEntry(1 + i, fat.used == 1 ? 0x0FFFFFFF : 2 + i);
        fat.used = fat.used > 1 + i ? fat.used : 1 + i;
    }
}

static uint32_t getChecksum(const uint8_t* from, uint32_t length) {
    uint32_t sum = 0xFFFFFFFF;

    while (length-- > 0) {
        sum ^= *from++;
        for (int i = 0; i < 8; i++) {
            sum = sum >> 1 ^ (sum & 1 ? 0xEDB88320 : 0);
        }
    }
    return ~sum;
}

#define GPT_TABLE_SIZE (128 * 128)

static uint8_t* getGPT(bool isBackup) {
    return diskAt(isBackup ? drive.lastSector : 1);
}

static uint8_t* getGPTEntry(bool isBackup, uint32_t index) {
    return diskAt(isBackup ? drive.lastSector - GPT_TABLE_SIZE / drive.sectorSize : 2) + index * 128;
}

static void updateGPTChecksums(bool isBackup) {
    uint8_t* header = getGPT(isBackup);

    put32(&header[88], getChecksum(getGPTEntry(isBackup, 0), GPT_TABLE_SIZE));
    put32(&header[16], 0);
    put32(&header[16], getChecksum(header, 92));
}

static void setGPTEntry(uint32_t index, const char* type, uint64_t first, uint64_t last) {
    for (int i = 0; i < 2; i++) {
        uint8_t* entry = getGPTEntry(i, index);

        memcpy(entry, type, 16);
        memset(&entry[16], index + 1, 16);
        put64(&entry[32], first);
        put64(&entry[40], last);
        updateGPTChecksums(i);
    }
}

#define GPT_TYPE_EFI   "\x28\x73\x2A\xC1\x1F\xF8\xD2\x11\xBA\x4B\x00\xA0\xC9\x3E\xC9\x3B"
#define GPT_TYPE_DATA  "\xA2\xA0\xD0\xEB\xE5\xB9\x33\x44\x87\xC0\x68\xB6\xB7\x26\x99\xC7"
#define GPT_TYPE_LINUX "\xAF\x3D\xC6\x0F\x83\x84\x72\x47\x8E\x79\x3D\x69\xD8\x47\x7D\xE4"

// An EFI system partition and one with something else come first.
static void addGPT(void) {
    const uint32_t first = fat.layout->partition;

    memset(drive.disk, 0, 512);
    drive.disk[446 + 4] = 0xEE;
    put32(&drive.disk[446 + 8], 1);
    put32(&drive.disk[446 + 12], drive.lastSector < 0xFFFFFFFF ? drive.lastSector : 0xFFFFFFFF);
    put16(&drive.disk[510], 0xAA55);

    for (int i = 0; i < 2; i++) {
        uint8_t* header = getGPT(i);

        memcpy(header, "EFI PART\0\0\1\0\x5C", 13);
        put64(&header[24], i ? drive.lastSector : 1);
        put64(&header[32], i ? 1 : drive.lastSector);
        put32(&header[40], 2 + GPT_TABLE_SIZE / drive.sectorSize);
        put64(&header[48], drive.lastSector - 1 - GPT_TABLE_SIZE / drive.sectorSize);
        put64(&header[72], sectorOf(getGPTEntry(i, 0)));
        put32(&header[80], 128);
        put32(&header[84], 128);
    }
    memcpy(&drive.disk[(first - 1) * drive.sectorSize], fat.start, 512);
    setGPTEntry(0, GPT_TYPE_EFI, first - 1, first - 1);
    setGPTEntry(1, GPT_TYPE_LINUX, first - 2, first - 2);
    setGPTEntry(5, GPT_TYPE_DATA, sectorOf(fat.start), sectorOf(fat.start) + fat.size / drive.sectorSize - 1);
}

static void formatVolume(const FATLayout* layout) {
    const uint32_t backup   = layout->hasGPT ? GPT_TABLE_SIZE + layout->driveSectorSize : 0;
    const uint32_t size     = DISK_SIZE - layout->partition * layout->driveSectorSize - backup;
    const uint32_t sectors  = size / layout->sectorSize;
    const uint32_t rootSize = layout->bits == 32 ? 0 : 512 * 32;
    const uint32_t reserved = 3;
    uint8_t*       boot;

    newDrive(6);
    drive.sectorSize = layout->driveSectorSize;
    drive.lastSector = DISK_SIZE / drive.sectorSize - 1 + layout->gap;
    drive.gapStart   = layout->partition;
    drive.gapLength  = layout->gap;
    memset(drive.disk, 0, sizeof(drive.disk));
    if (layout->partition != 0) {
        memset(drive.disk, 0x90, 446);
        drive.disk[446 + 16 + 4] = 0x0C; // The second entry
        put32(&drive.disk[446 + 16 + 8], layout->partition);
        put32(&drive.disk[446 + 16 + 12], size / layout->driveSectorSize);
        put16(&drive.disk[510], 0xAA55);
    }

    boot            = &drive.disk[layout->partition * layout->driveSectorSize];
    fat.layout      = layout;
    fat.start       = boot;
    fat.clusterSize = layout->sectorSize * layout->sectorsPerCluster;
    fat.used        = 1;
    fat.size        = size;
    if (layout->bits == EXFAT) {
        formatExFAT(size);
        return;
    }
    fat.tableSize    = ((size / fat.clusterSize + 2) * layout->bits / 8 / layout->sectorSize + 1) * layout->sectorSize;
    fat.tables       = &boot[reserved * layout->sectorSize];
    fat.root         = &fat.tables[2 * fat.tableSize];
    fat.clusters     = &fat.root[rootSize];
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

static void formatFAT(const FATLayout* layout) {
    formatVolume(layout);
    if (layout->hasGPT) {
        addGPT();
    }
}

static uint32_t addFATEntry(uint8_t* folder, uint32_t index, const char* shortName, uint8_t attributes, uint32_t cluster, uint32_t size) {
    uint8_t* entry = &folder[index * 32];

    memset(entry, 0, 32);
    memcpy(entry, shortName, 11);
    entry[11] = attributes;
    put16(&entry[20], fat.layout->bits == 32 ? cluster >> 16 : 0x7777); // Something else on FAT12 and FAT16
    put16(&entry[26], cluster);
    put32(&entry[28], size);
    return index + 1;
}

static uint32_t addLongName(uint8_t* folder, uint32_t index, const char* longName, const char* shortName) {
    static const uint8_t offsets[] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};
    const uint32_t       length = strlen(longName), parts = (length + 12) / 13;
    uint8_t              sum = 0;

    for (int i = 0; i < 11; i++) {
        sum = (sum >> 1) + (sum << 7) + (uint8_t)shortName[i];
    }
    for (uint32_t part = parts; part > 0; part--, index++) {
        uint8_t* entry = &folder[index * 32];

        memset(entry, 0, 32);
        entry[0]  = part | (part == parts ? 0x40 : 0);
        entry[11] = 0x0F;
        entry[13] = sum;
        for (uint32_t i = 0; i < 13; i++) {
            const uint32_t position  = (part - 1) * 13 + i;
            const uint32_t character = position < length ? (uint8_t)longName[position] : position == length ? 0
                                                                                                            : 0xFFFF;
            put16(&entry[offsets[i]], character == '#' ? 0x20AC : character); // Not in Latin-1
        }
    }
    return index;
}

#define FOLDER_ENTRIES 300 // Several clusters

// The checksum and the entries of the name come after the others are filled in.
static uint32_t addExFATEntry(uint8_t* folder, uint32_t index, const char* name, uint8_t attributes, uint8_t flags, uint32_t cluster, uint32_t size, uint32_t written) {
    uint8_t*       entry  = &folder[index * 32];
    const uint32_t length = strlen(name), count = 2 + (length + 14) / 15;
    uint32_t       sum = 0;

    memset(entry, 0, count * 32);
    entry[0]  = 0x85;
    entry[1]  = count - 1;
    entry[4]  = attributes;
    entry[32] = 0xC0;
    entry[33] = flags;
    entry[35] = length;
    put32(&entry[40], written);
    put32(&entry[52], cluster);
    put32(&entry[56], size);
    for (uint32_t i = 0; i < length; i++) {
        entry[(2 + i / 15) * 32] = 0xC1;
        put16(&entry[(2 + i / 15) * 32 + 2 + i % 15 * 2], name[i] == '#' ? 0x20AC : name[i]);
    }
    for (uint32_t i = 0; i < count * 32; i++) {
        if (i != 2 && i != 3) {
            sum = ((sum & 1) << 15 | sum >> 1) + entry[i];
            sum &= 0xFFFF;
        }
    }
    put16(&entry[2], sum);
    return index + count;
}

// Clusters that follow each other aren't in the table.
static uint32_t storeContiguous(const void* source, uint32_t size) {
    const uint32_t first = fat.used + 1;

    memcpy(fatCluster(first), source, size);
    for (uint32_t i = 0; i < size; i += fat.clusterSize) {
        setTableEntry(++fat.used, 0); // Only marks it in the bitmap
    }
    return first;
}

static void fillExFAT(void) {
    static uint8_t folder[(3 * FOLDER_ENTRIES + 20) * 32], root[96 * 32];
    static char    longName[201];
    const uint32_t chained = storeData(script, sizeof(script) - 1), contiguous = storeContiguous(script, sizeof(script) - 1);
    uint32_t       index = 0, cluster, broken;
    char           name[16];

    memset(folder, 0, sizeof(folder));
    memset(root, 0, sizeof(root));

    for (int i = 0; i < FOLDER_ENTRIES; i++) {
        sprintf(name, "file%04d.bin", i);
        index = addExFATEntry(folder, index, name, 0x20, 1, chained, 256 * 1024, 256 * 1024);
    }
    index    = addExFATEntry(folder, index, "My script, the last one.script", 0x20, 1, chained, sizeof(script) - 1, sizeof(script) - 1);
    cluster  = storeContiguous(folder, sizeof(folder)); // Not a whole number of clusters, but that's its size

    root[0]  = 0x83; // The name of the drive
    root[32] = 0x81;
    put32(&root[32 + 20], 2);
    put32(&root[32 + 24], (fat.clusterCount + 7) / 8);
    index = addExFATEntry(root, 2, "System Volume Information", 0x16, 3, cluster, sizeof(folder), sizeof(folder));
    index = addExFATEntry(root, index, "deleted.bin", 0x20, 1, chained, 256 * 1024, 256 * 1024);
    for (int i = 1; i <= 3; i++) {
        root[(index - i) * 32] &= 0x7F;
    }
    broken = index;
    index  = addExFATEntry(root, index, "broken.bin", 0x20, 1, chained, 256 * 1024, 256 * 1024);
    root[broken * 32 + 2] ^= 1;
    index = addExFATEntry(root, index, "one piece.script", 0x20, 3, contiguous, sizeof(script) - 1, sizeof(script) - 1);
    index = addExFATEntry(root, index, "partly written.script", 0x20, 3, contiguous, sizeof(script) - 1, 10000);
    index = addExFATEntry(root, index, "euro#.bin", 0x20, 1, chained, 256 * 1024, 256 * 1024);
    memset(longName, 'x', 200);
    index = addExFATEntry(root, index, longName, 0x20, 1, chained, 256 * 1024, 256 * 1024);
    index = addExFATEntry(root, index, "A folder", 0x10, 3, cluster, sizeof(folder), sizeof(folder));
    put32(&fat.start[96], storeData(root, sizeof(root)));
}

static void fillFAT(void) {
    static uint8_t folder[(FOLDER_ENTRIES + 20) * 32], root[64 * 32];
    static char    longName[256];
    uint32_t       file;
    uint32_t       index = 0, cluster;
    char           name[12];

    if (fat.layout->bits == EXFAT) {
        fillExFAT();
        return;
    }
    file = storeData(script, sizeof(script) - 1);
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
    if (fat.layout->activeTable == 0) {
        memcpy(&fat.tables[fat.tableSize], fat.tables, fat.tableSize);
    }
}

static const DirEntry* findEntry(const DirEntry* entries, int count, const char* name) {
    for (int i = 0; i < count; i++) {
        if (strcmp(entries[i].name, name) == 0) {
            return &entries[i];
        }
    }
    return NULL;
}

static const FATLayout fatLayouts[] = {
    {   12,  512,  512, 2,  0, 0, false,                     0},
    {   12,  512,  512, 8, 63, 0, false,                     0},
    {   16,  512,  512, 1,  0, 0, false,                     0},
    {   16,  512,  512, 1, 63, 0, false,                     0},
    {   32,  512,  512, 1,  0, 0, false,                     0},
    {   32,  512,  512, 4, 64, 1, false,                     0},
    {   32, 4096, 4096, 1,  8, 0, false,                     0},
    {   12, 4096,  512, 4,  0, 0, false,                     0}, // Copied from another drive
    {   32,  512, 4096, 2, 63, 0, false,                     0},
    {EXFAT,  512,  512, 1,  0, 0, false,                     0},
    {EXFAT,  512,  512, 8, 63, 0, false,                     0},
    {EXFAT, 4096, 4096, 2,  8, 0, false,                     0},
    {EXFAT, 4096,  512, 4,  0, 0, false,                     0},
    {   32,  512,  512, 2, 64, 0,  true,                     0},
    {   12, 4096, 4096, 1,  8, 0,  true,                     0},
    {EXFAT,  512,  512, 4, 64, 0,  true,                     0},
    {EXFAT, 4096, 4096, 1,  8, 0,  true,                     0},
    {   32,  512,  512, 2, 64, 0,  true, 0x100000000ULL - 2000}, // 2 TB is in the middle of the volume
    {EXFAT,  512,  512, 4, 64, 0,  true, 0x100000000ULL - 3000},
    {   16,  512,  512, 1, 64, 0,  true,           0x17FFFFFFF},
    {EXFAT, 4096, 4096, 1,  8, 0,  true,        0x123456789ULL},
};

static void testFAT(void) {
    static DirEntry  entries[400];
    static FATVolume volume;
    USB_STORAGE_INFO info;
    const DirEntry * file, *folder;
    DirEntry         other;
    char             cut[DIRENTRY_NAME_MAX + 1];
    int              count;

    startTest("File browser: FAT12, FAT16, FAT32 and exFAT");
    resetXbox(MODCHIP_ID_V1, false);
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
        CHECK(volume.isExFAT == (fatLayouts[i].bits == EXFAT) && (volume.isExFAT || volume.entryBits == fatLayouts[i].bits));
        CHECK(volume.clusterSize == fat.clusterSize && volume.clusterCount == fat.clusterCount);
        count = FATReadDir(&volume, &volume.root, entries, 400);
        if (volume.isExFAT) {
            CHECK(count == 5 && findEntry(entries, count, "euro?.bin") && findEntry(entries, count, cut));
            file = findEntry(entries, count, "one piece.script");
            CHECK(file != NULL && file->isContiguous && readFile(&volume, file, data) && memcmp(data, script, sizeof(script) - 1) == 0);
            file = findEntry(entries, count, "partly written.script");
            memset(data, 0xEE, sizeof(data));
            CHECK(file != NULL && readFile(&volume, file, data) && memcmp(data, script, 10000) == 0);
            CHECK(data[10000] == 0 && data[sizeof(script) - 2] == 0 && data[sizeof(script) - 1] == 0xEE);
        } else {
            CHECK(count == 7 && findEntry(entries, count, "SHORT.BIN") && findEntry(entries, count, "lower.bin") && findEntry(entries, count, "mixed.BIN"));
            CHECK(findEntry(entries, count, "NOEXT") && findEntry(entries, count, "euro?.bin") && findEntry(entries, count, cut));
        }
        CHECK(FATReadDir(&volume, &volume.root, entries, 3) == 3);
        count  = FATReadDir(&volume, &volume.root, entries, 400);
        folder = findEntry(entries, count, "A folder");
        CHECK(folder != NULL && folder->isDirectory && (folder->size == 0 || volume.isExFAT));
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
        for (uint32_t size = 0; size < sizeof(script); size += 997) {
            other      = *file;
            other.size = size;
            memset(data, 0xEE, sizeof(data));
            CHECK(readFile(&volume, &other, data) && memcmp(data, script, size) == 0 && data[size] == 0xEE);
        }

        // Longer than its chain
        other      = *file;
        other.size = (sizeof(script) / fat.clusterSize + 1) * fat.clusterSize + 1;
        CHECK(readFile(&volume, &other, data) == false);
        other.size  = 1;
        other.start = 0;
        CHECK(readFile(&volume, &other, data) == false);
        other.start = fat.clusterCount + 2;
        CHECK(readFile(&volume, &other, data) == false && FATReadDir(&volume, &other, entries, 400) == -1);
        other.start = fat.clusterCount + 1; // The last one
        CHECK(readFile(&volume, &other, data));
        CHECK(drive.writes == 0);

        CHECK(drive.gapUses == 0);

        // Another drive in the same place
        unplug(0);
        plug(0);
        CHECK(FATReadDir(&volume, &volume.root, entries, 400) == -1 && readFile(&volume, &other, data) == false);
        unplug(0);
    }
}

static uint8_t  snapshot[DISK_SIZE], original[DISK_SIZE];

static uint32_t countUsedClusters(void) {
    const uint8_t* table = &fat.tables[fat.layout->activeTable * fat.tableSize];
    uint32_t       used  = 0;

    for (uint32_t cluster = 2; cluster < fat.clusterCount + 2; cluster++) {
        const uint32_t nibble = cluster * (fat.layout->bits / 4);

        if (fat.layout->bits == EXFAT) {
            used += fat.clusters[(cluster - 2) / 8] >> (cluster - 2) % 8 & 1;
        } else if (fat.layout->bits == 12) {
            used += ((table[nibble / 2] | table[nibble / 2 + 1] << 8) >> (nibble % 2 * 4) & 0xFFF) != 0;
        } else if (fat.layout->bits == 16) {
            used += (table[nibble / 2] | table[nibble / 2 + 1]) != 0;
        } else {
            used += (table[nibble / 2] | table[nibble / 2 + 1] | table[nibble / 2 + 2] | (table[nibble / 2 + 3] & 0x0F)) != 0;
        }
    }
    return used;
}

static bool openFAT(FATVolume* volume) {
    USB_STORAGE_INFO info;
    return UsbStorageOpen(0, &info) == 0 && FATOpenUSBDrive(0, &info, volume);
}

static bool findDump(FATVolume* volume, const char* name, DirEntry* file) {
    DirEntry folder;

    return FATFind(volume, &volume->root, "xblast", &folder) == 1 && folder.isDirectory &&
           FATFind(volume, &folder, "EEPROMS", &folder) == 1 && folder.isDirectory && FATFind(volume, &folder, name, file) == 1;
}

// What was there before is still the same.
static bool isOldFileFine(FATVolume* volume) {
    DirEntry file;

    memset(data, 0xEE, sizeof(data));
    return FATFind(volume, &volume->root, "A FOLDER", &file) == 1 && FATFind(volume, &file, "my script, the last one.script", &file) == 1 &&
           readFile(volume, &file, data) && memcmp(data, script, sizeof(script) - 1) == 0;
}

static bool areTablesFine(void) {
    if (fat.layout->bits == EXFAT) {
        return (fat.start[106] & 2) == 0; // Not marked as damaged
    }
    return fat.layout->activeTable != 0 || memcmp(fat.tables, &fat.tables[fat.tableSize], fat.tableSize) == 0;
}

static void testWriting(void) {
    static FATVolume volume;
    static char      longest[] = "The longest name that can be used here has 109 characters, one less than what a list can show, the rest i.bin";
    DirEntry         file, other;
    char             name[32];
    int              count;
    uint32_t         used;

    startTest("USB backups: FAT12, FAT16, FAT32 and exFAT");
    resetXbox(MODCHIP_ID_V1, false);
    for (int i = 0; i < sizeof(fatLayouts) / sizeof(fatLayouts[0]); i++) {
        formatFAT(&fatLayouts[i]);
        fillFAT();
        plug(0);

        memcpy(original, drive.disk, sizeof(original));

        count = 40;
        for (int j = 1; j <= count; j++) {
            SELECT("usb0:|Save in \\XBlast\\eeproms", dumpEEPROM(NULL));
            sprintf(name, "\\eeprom_%d.bin\" (256", j);
            CHECK(contains(menusShown, "<Save to>C:;E:;usb0:;") && contains(screen, "Success.") && contains(screen, name));
        }

        CHECK(openFAT(&volume) && isOldFileFine(&volume) && areTablesFine());
        for (int j = 1; j <= count; j++) {
            sprintf(name, "eeprom_%d.bin", j);
            CHECK(findDump(&volume, name, &file) && strcmp(file.name, name) == 0 && file.size == 256);
            CHECK(readFile(&volume, &file, data) && memcmp(data, &origEeprom, 256) == 0);
        }

        // Names
        CHECK(FATWriteFile(&volume, &volume.root, longest, (uint8_t*)script, 1) && FATFind(&volume, &volume.root, longest, &file) == 1 && strcmp(file.name, longest) == 0);
        CHECK(FATWriteFile(&volume, &volume.root, "UPPER.BIN", (uint8_t*)script, 2) && FATFind(&volume, &volume.root, "upper.bin", &file) == 1 && file.size == 2);
        CHECK(FATWriteFile(&volume, &volume.root, "with space.a.b", (uint8_t*)script, 3) && FATFind(&volume, &volume.root, "with space.a.b", &file) == 1 && file.size == 3);
        memcpy(snapshot, drive.disk, sizeof(snapshot));
        CHECK(FATWriteFile(&volume, &volume.root, "Upper.bin", (uint8_t*)script, 9) == false);
        CHECK(FATWriteFile(&volume, &volume.root, "", (uint8_t*)script, 9) == false && FATWriteFile(&volume, &volume.root, "a/b", (uint8_t*)script, 9) == false);
        CHECK(FATWriteFile(&volume, &volume.root, "end.", (uint8_t*)script, 9) == false && FATWriteFile(&volume, &volume.root, "..", (uint8_t*)script, 9) == false);
        CHECK(FATWriteFile(&volume, &volume.root, "The longest name that can be used here has 109 characters, one less than what a list can show, the rest i!.bin", (uint8_t*)script, 9) == false);
        CHECK(FATWriteFile(&volume, &volume.root, "empty", (uint8_t*)script, 0) == false && FATMakeDir(&volume, &volume.root, "UPPER.BIN", &file) == false);
        CHECK(FATFind(&volume, &volume.root, "nothing", &file) == 0 && memcmp(snapshot, drive.disk, sizeof(snapshot)) == 0);

        // Each cluster is accounted for
        CHECK(FATMakeDir(&volume, &volume.root, "Big ones", &other) && other.isDirectory && FATMakeDir(&volume, &volume.root, "big ones", &file) && file.start == other.start);
        used = countUsedClusters();
        CHECK(FATWriteFile(&volume, &other, "exact.bin", (uint8_t*)script, 4 * fat.clusterSize > 32768 ? 32768 : 4 * fat.clusterSize));
        CHECK(countUsedClusters() == used + (4 * fat.clusterSize > 32768 ? 32768 / fat.clusterSize : 4));
        CHECK(FATWriteFile(&volume, &other, "plus one.bin", (uint8_t*)script, 2 * fat.clusterSize + 1));
        CHECK(countUsedClusters() == used + (4 * fat.clusterSize > 32768 ? 32768 / fat.clusterSize : 4) + 3);

        // Until it's full
        for (int j = 0; j < 1000; j++) {
            sprintf(name, "%d.bin", j);
            memcpy(snapshot, drive.disk, sizeof(snapshot));
            if (FATWriteFile(&volume, &other, name, expected, 300000 + j) == false) {
                CHECK(memcmp(snapshot, drive.disk, sizeof(snapshot)) == 0 && j > 1);
                count = j;
                break;
            }
        }
        for (int j = 0; j < count; j++) {
            sprintf(name, "%d.bin", j);
            CHECK(FATFind(&volume, &other, name, &file) == 1 && file.size == 300000 + j && readFile(&volume, &file, data) && memcmp(data, expected, file.size) == 0);
        }
        CHECK((fat.clusterCount - countUsedClusters()) * fat.clusterSize < 300000 + count + fat.clusterSize);
        CHECK(isOldFileFine(&volume) && areTablesFine() && findDump(&volume, "eeprom_1.bin", &file));

        // Nothing else on the drive changed
        CHECK(drive.gapUses == 0);
        used = fat.start - drive.disk;
        CHECK(memcmp(drive.disk, original, used) == 0 && memcmp(&fat.start[fat.size], &original[used + fat.size], DISK_SIZE - used - fat.size) == 0);
        unplug(0);
    }

    // The root of FAT12 and FAT16 has a fixed size
    formatFAT(&fatLayouts[2]);
    memset(fat.root, 'A', 512 * 32 - 32);
    plug(0);
    memcpy(snapshot, drive.disk, sizeof(snapshot));
    CHECK(openFAT(&volume) && FATMakeDir(&volume, &volume.root, "XBlast", &file) == false && memcmp(snapshot, drive.disk, sizeof(snapshot)) == 0);
    CHECK(FATMakeDir(&volume, &volume.root, "XBLAST", &file)); // A single entry
    unplug(0);

    // Old data after the end of a folder isn't part of it
    formatFAT(&fatLayouts[2]);
    memset(fat.root, 'A', 512 * 32);
    fat.root[64] = 0;
    plug(0);
    CHECK(openFAT(&volume) && FATMakeDir(&volume, &volume.root, "XBlast", &file) && fat.root[128] == 0 && fat.root[160] == 'A');
    CHECK(FATFind(&volume, &volume.root, "XBlast", &file) == 1);
    unplug(0);

    startTest("USB backups: selecting a folder");
    for (int i = 0; i < sizeof(fatLayouts) / sizeof(fatLayouts[0]); i++) {
        DirEntry folder;

        formatFAT(&fatLayouts[i]);
        fillFAT();
        plug(0);
        SELECT("usb0:|[A folder]|Save here", dumpEEPROM(NULL));
        CHECK(contains(screen, "Saved to \"usb0:\\A folder\\eeprom_1.bin\""));
        SELECT("usb0:|Save here", dumpEEPROM(NULL));
        CHECK(contains(screen, "Saved to \"usb0:\\eeprom_1.bin\""));
        CHECK(openFAT(&volume) && isOldFileFine(&volume) && areTablesFine());
        CHECK(FATFind(&volume, &volume.root, "A folder", &folder) == 1 && FATFind(&volume, &folder, "eeprom_1.bin", &file) == 1 && file.size == 256);
        CHECK(FATFind(&volume, &volume.root, "eeprom_1.bin", &file) == 1 && readFile(&volume, &file, data) && memcmp(data, &origEeprom, 256) == 0);
        CHECK(FATFind(&volume, &volume.root, "XBlast", &file) == 0);
        unplug(0);
    }

    startTest("USB backups: drives that can't be used");
    formatFAT(&fatLayouts[4]);
    fillFAT();
    plug(0);
    drive.writeProtected = true;
    SELECT("usb0:|Save in \\XBlast\\eeproms", dumpEEPROM(NULL));
    CHECK(contains(screen, "Unable to write to \"usb0:\\XBlast\\eeproms\""));
    memset(fat.start, 0, 512);
    SELECT("usb0:", dumpEEPROM(NULL));
    CHECK(contains(screen, "No readable FAT, exFAT or FATX"));
    drive.noMedium = true;
    SELECT("usb0:", dumpEEPROM(NULL));
    CHECK(contains(screen, "no card"));
    driveInfo[0].exists = false;
    SELECT("", dumpEEPROM(NULL));
    CHECK(contains(menusShown, "<Save to>usb0:;"));
    unplug(0);
    SELECT("", dumpEEPROM(NULL));
    CHECK(contains(menusShown, "<Save to>No drive connected;"));
}

// Unplugged at each step. Nothing that was there gets lost, and there's no backup with something else in it.
static void testUnpluggedWhileWriting(void) {
    static const int layouts[] = {1, 2, 5, 10, 11, 13, 16, 17, 20};
    static FATVolume volume;

    startTest("USB backups: unplugged while writing");
    resetXbox(MODCHIP_ID_V1, false);
    for (int i = 0; i < sizeof(layouts) / sizeof(layouts[0]); i++) {
        uint32_t found = 0, steps;

        formatFAT(&fatLayouts[layouts[i]]);
        fillFAT();
        memcpy(original, drive.disk, sizeof(original));

        for (steps = 1; steps < 2000; steps++) {
            DirEntry file;
            bool     isDone, isFound;

            memcpy(drive.disk, original, sizeof(original));
            drive.unplugged   = false;
            drive.unplugAfter = steps;
            drive.phase       = PHASE_COMMAND;
            plug(0);
            startSelect("usb0:|Save in \\XBlast\\eeproms");
            saveDump("eeproms", "eeprom", expected, 20000);
            endSelect(); // Can be unplugged before there's something to select
            isDone = drive.unplugged == false;
            unplug(0);

            drive.unplugged   = false;
            drive.unplugAfter = 0;
            drive.phase       = PHASE_COMMAND;
            drive.halted[0] = drive.halted[1] = false;
            plug(0);
            CHECK(openFAT(&volume) && isOldFileFine(&volume));
            isFound = findDump(&volume, "eeprom_1.bin", &file);
            CHECK(isFound == false || (file.size == 20000 && readFile(&volume, &file, data) && memcmp(data, expected, 20000) == 0));
            CHECK(drive.gapUses == 0 && (contains(screen, "Success.") == false || isFound));
            found += isFound;

            // It works the second time
            SELECT("usb0:|Save in \\XBlast\\eeproms", saveDump("eeproms", "eeprom", expected, 20000));
            CHECK(contains(screen, isFound ? "eeprom_2.bin" : "eeprom_1.bin"));
            CHECK(openFAT(&volume) && isOldFileFine(&volume) && findDump(&volume, isFound ? "eeprom_2.bin" : "eeprom_1.bin", &file));
            CHECK(readFile(&volume, &file, data) && memcmp(data, expected, 20000) == 0);
            unplug(0);
            if (isDone) {
                break;
            }
        }
        CHECK(steps > 50 && steps < 2000 && found < steps / 2);
    }
}

static bool hasCopy(FATVolume* volume) {
    DirEntry folder, inside, file;

    return FATFind(volume, &volume->root, "src", &folder) == 1 && FATFind(volume, &folder, "empty", &file) == 1 && file.size == 0 && file.start == 0 &&
           FATFind(volume, &folder, "a long name.bin", &file) == 1 && file.size == 200000 && readFile(volume, &file, data) && memcmp(data, expected, 200000) == 0 &&
           FATFind(volume, &folder, "sub", &inside) == 1 && FATFind(volume, &inside, "small.bin", &file) == 1 && file.size == 5;
}

static void pressButtons(const char* pressed) {
    buttons = pressed;
    openFileExplorer(NULL);
    CHECK(*buttons == '\0');
}

static void testExplorer(void) {
    static FATVolume volume;
    const FileSource nothing = {0};
    static DirEntry  entries[400];
    const DirEntry*  entry;
    FATXPartition*   partition;
    DirEntry         file;
    int              folder, count;

    startTest("File explorer: FAT12, FAT16, FAT32 and exFAT");
    for (int i = 0; i < sizeof(fatLayouts) / sizeof(fatLayouts[0]); i++) {
        uint32_t used;

        resetXbox(MODCHIP_ID_V1, false);
        formatDisk();
        formatFAT(&fatLayouts[i]); // Also changes expected
        fillFAT();
        for (int j = 0; j < sizeof(expected); j++) {
            expected[j] = i + j * 7 + (j >> 8);
        }
        partition = FATXOpenDrive(0, 'E');
        folder    = FATXMakeDir(partition, FATX_ROOT_FAT_CLUSTER, "src");
        CHECK(FATXWriteFile(partition, folder, "a long name.bin", expected, 200000) && FATXWriteFileFrom(partition, folder, "empty", &nothing, 0));
        folder = FATXMakeDir(partition, folder, "sub");
        CHECK(FATXWriteFile(partition, folder, "small.bin", expected, 5));
        CloseFATXPartition(partition);

        plug(0);
        used = countUsedClusters();

        // There and back
        SELECT("Copy to the other panel", pressButtons("rddAldAdS"));
        CHECK(openFAT(&volume) && hasCopy(&volume) && isOldFileFine(&volume) && areTablesFine() && countUsedClusters() > used);
        SELECT("Move to the other panel", pressButtons("rAlddAdS"));
        CHECK(contains(menusShown, "<src>Copy") && openFAT(&volume) && FATFind(&volume, &volume.root, "src", &file) == 0);
        CHECK(isOldFileFine(&volume) && areTablesFine() && countUsedClusters() == used);
        partition = FATXOpenDrive(0, 'C');
        CHECK(FATXFind(partition, FATX_ROOT_FAT_CLUSTER, "src", &file) == 1 && FATXFind(partition, file.start, "a long name.bin", &file) == 1);
        {
            FilePosition position = {0};
            CHECK(file.size == 200000 && FATXReadNext(partition, &file, &position, data, 200000) && memcmp(data, expected, 200000) == 0);
        }
        CloseFATXPartition(partition);

        // On the drive itself, then what's left is deleted
        SELECT("Copy to the other panel", pressButtons("rddAlAS"));
        SELECT("Copy to the other panel", pressButtons("rddAAlddAdS"));
        CHECK(openFAT(&volume) && FATFind(&volume, &volume.root, "A folder", &file) == 1 && FATFind(&volume, &file, "src", &file) == 1 && hasCopy(&volume));
        SELECT("Delete|Delete", pressButtons("ddAdSlBddAAS"));
        CHECK(openFAT(&volume) && isOldFileFine(&volume) && areTablesFine());
        CHECK(FATFind(&volume, &volume.root, "src", &file) == 0 && FATFind(&volume, &volume.root, "A folder", &file) == 1 && FATFind(&volume, &file, "src", &file) == 0);
        CHECK(countUsedClusters() == used);

        // Read in parts
        volume.showHidden = true;
        count             = FATReadDir(&volume, &volume.root, entries, 400);
        CHECK(findEntry(entries, count, "System Volume Information"));
        entry = findEntry(entries, count, volume.isExFAT ? "partly written.script" : "A folder");
        CHECK(entry != NULL && FATDelete(&volume, &volume.root, findEntry(entries, count, "A folder")) == false); // Not empty
        if (volume.isExFAT && entry != NULL) {
            for (uint32_t step = 512; step <= 65536; step *= 2) {
                FilePosition position = {0};

                memset(data, 0xEE, sizeof(data));
                while (position.offset < entry->size) {
                    const uint32_t left = entry->size - position.offset;
                    if (FATReadNext(&volume, entry, &position, &data[position.offset], left < step ? left : step) == false) {
                        CHECK(false);
                        break;
                    }
                }
                CHECK(memcmp(data, script, 10000) == 0 && data[10000] == 0 && data[entry->size - 1] == 0 && data[entry->size] == 0xEE);
            }
            // Clusters that aren't chained
            entry = findEntry(entries, count, "one piece.script");
            CHECK(entry != NULL && FATDelete(&volume, &volume.root, entry));
            CHECK(countUsedClusters() == used - (sizeof(script) - 1 + fat.clusterSize - 1) / fat.clusterSize);
        }

        // A name longer than what can be shown. Nothing else goes away.
        for (int j = 0; j < count; j++) {
            if (strlen(entries[j].name) == DIRENTRY_NAME_MAX) {
                CHECK(FATDelete(&volume, &volume.root, &entries[j]) && FATDelete(&volume, &volume.root, &entries[j]) == false);
            }
        }
        CHECK(FATReadDir(&volume, &volume.root, entries, 400) == count - (volume.isExFAT ? 2 : 1));

        drive.writeProtected = true;
        CHECK(FATDelete(&volume, &volume.root, &entries[count - 3]) == false);
        CHECK(drive.gapUses == 0);
        unplug(0);
    }

    startTest("File explorer: another drive in the same place");
    resetXbox(MODCHIP_ID_V1, false);
    formatDisk();
    formatFAT(&fatLayouts[4]);
    fillFAT();
    plug(0);
    clearScreen();
    pressButtons("rddAlddABdA");
    CHECK(contains(screen, "usb0:\\") && contains(screen, "[A folder]") && contains(screen, "Unable") == false);
    unplug(0);
}

// Unplugged at each step
static void testUnpluggedWhileDeleting(void) {
    static const int layouts[] = {1, 2, 5, 10, 13, 16};
    static FATVolume volume;
    DirEntry         file;

    startTest("File explorer: unplugged while deleting");
    resetXbox(MODCHIP_ID_V1, false);
    for (int i = 0; i < sizeof(layouts) / sizeof(layouts[0]); i++) {
        uint32_t steps, used, kept = 0;

        formatFAT(&fatLayouts[layouts[i]]);
        fillFAT();
        plug(0);
        used = countUsedClusters();
        CHECK(openFAT(&volume) && FATWriteFile(&volume, &volume.root, "delete me, please.bin", expected, 20000));
        unplug(0);
        memcpy(original, drive.disk, sizeof(original));

        for (steps = 1; steps < 2000; steps++) {
            bool isDeleted = false, isDone;

            memcpy(drive.disk, original, sizeof(original));
            drive.unplugged = false;
            drive.phase     = PHASE_COMMAND;
            plug(0);
            CHECK(openFAT(&volume) && FATFind(&volume, &volume.root, "delete me, please.bin", &file) == 1);
            drive.unplugAfter = steps;
            isDeleted         = FATDelete(&volume, &volume.root, &file);
            isDone            = drive.unplugged == false;
            unplug(0);

            drive.unplugged   = false;
            drive.unplugAfter = 0;
            drive.phase       = PHASE_COMMAND;
            drive.halted[0] = drive.halted[1] = false;
            plug(0);
            CHECK(openFAT(&volume) && isOldFileFine(&volume));
            if (FATFind(&volume, &volume.root, "delete me, please.bin", &file) == 1) {
                CHECK(isDeleted == false && file.size == 20000 && readFile(&volume, &file, data) && memcmp(data, expected, 20000) == 0);
                CHECK(FATDelete(&volume, &volume.root, &file) && countUsedClusters() == used);
                kept++;
            }
            unplug(0);
            if (isDone) {
                CHECK(isDeleted && countUsedClusters() == used);
                break;
            }
        }
        CHECK(steps > 10 && steps < 2000 && kept > 0 && kept < steps);
    }
}

static void testGPT(void) {
    static const int layouts[] = {13, 14, 15, 16, 17, 18, 19, 20};
    static FATVolume volume;
    USB_STORAGE_INFO info;
    DirEntry         file;
    uint32_t         seed = 1;

    startTest("File browser: GPT partition tables");
    resetXbox(MODCHIP_ID_V1, false);
    for (int i = 0; i < sizeof(layouts) / sizeof(layouts[0]); i++) {
        formatFAT(&fatLayouts[layouts[i]]);
        fillFAT();
        memcpy(original, drive.disk, sizeof(original));
        plug(0);
        CHECK(openFAT(&volume) && volume.address == sectorOf(fat.start) * drive.sectorSize && isOldFileFine(&volume) && volume.isReadOnly == false);

        // The backup is used if there's anything wrong with the main one.
        getGPT(false)[40] ^= 1;
        CHECK(openFAT(&volume) && isOldFileFine(&volume));
        memcpy(drive.disk, original, sizeof(original));
        getGPTEntry(false, 5)[32] ^= 1;
        CHECK(openFAT(&volume) && isOldFileFine(&volume));
        memset(getGPT(false), 0, drive.sectorSize);
        CHECK(openFAT(&volume) && isOldFileFine(&volume));
        getGPTEntry(true, 5)[32] ^= 1;
        CHECK(openFAT(&volume) == false);

        // Without the main one, but it's on the drive
        memcpy(drive.disk, original, sizeof(original));
        drive.badSector = 1;
        CHECK(openFAT(&volume) && isOldFileFine(&volume));
        drive.badSector     = NO_SECTOR;

        // Left behind by an older partitioning
        drive.disk[446 + 4] = 0x07;
        CHECK(openFAT(&volume) == false);
        drive.disk[446 + 4] = 0;
        CHECK(openFAT(&volume) == false);

        // Both kinds of table
        memcpy(drive.disk, original, sizeof(original));
        drive.disk[446 + 16 + 4] = 0x0C;
        put32(&drive.disk[446 + 16 + 8], sectorOf(fat.start));
        memset(getGPT(false), 0, drive.sectorSize);
        memset(getGPT(true), 0, drive.sectorSize);
        if (sectorOf(fat.start) < 0x100000000ULL) {
            CHECK(openFAT(&volume) && isOldFileFine(&volume));
        }

        // Marked as read-only
        memcpy(drive.disk, original, sizeof(original));
        getGPTEntry(false, 5)[48 + 7] = 0x10;
        updateGPTChecksums(false);
        CHECK(openFAT(&volume) && isOldFileFine(&volume) && volume.isReadOnly);
        SELECT("usb0:|Save in \\XBlast\\eeproms", dumpEEPROM(NULL));
        CHECK(contains(screen, "write protected?") && drive.writes == 0);

        // Only an EFI system partition
        memcpy(drive.disk, original, sizeof(original));
        setGPTEntry(5, GPT_TYPE_EFI, sectorOf(fat.start), sectorOf(fat.start));
        SELECT("usb0:", runScriptFromHDD(NULL));
        CHECK(contains(screen, "No readable FAT, exFAT or FATX"));

        // Past the end of the drive, also once it's in bytes
        memcpy(drive.disk, original, sizeof(original));
        setGPTEntry(5, GPT_TYPE_DATA, drive.lastSector + 1, drive.lastSector + 2);
        CHECK(openFAT(&volume) == false);
        setGPTEntry(5, GPT_TYPE_DATA, sectorOf(fat.start), sectorOf(fat.start));
        for (int j = 0; j < 2; j++) {
            getGPTEntry(j, 5)[32 + 7] = 0x80;
            updateGPTChecksums(j);
        }
        CHECK(openFAT(&volume) == false);

        CHECK(drive.gapUses == 0);

        // Good checksums don't mean good values.
        for (int j = 0; j < 2000; j++) {
            uint8_t* header = getGPT(j & 1);

            memcpy(drive.disk, original, fat.start - drive.disk);
            memcpy(&fat.start[fat.size], &original[&fat.start[fat.size] - drive.disk], drive.disk + DISK_SIZE - &fat.start[fat.size]);
            if (j & 1) {
                getGPT(false)[0] = 0;
            }
            for (int k = 0; k < 3; k++) {
                seed = seed * 1103515245 + 12345;
                if (k == 0) {
                    header[8 + (seed >> 16) % 80] = seed >> 24;
                } else {
                    getGPTEntry(j & 1, 0)[(seed >> 16) % (128 * 6)] = seed >> 24;
                }
            }
            updateGPTChecksums(j & 1);
            CHECK(UsbStorageOpen(0, &info) == 0);
            if (FATOpenUSBDrive(0, &info, &volume)) {
                FATFind(&volume, &volume.root, "nothing", &file);
            }
        }
        unplug(0);
    }
}

static void testDamagedFAT(void) {
    static DirEntry  entries[10];
    static FATVolume volume;
    USB_STORAGE_INFO info;
    DirEntry         loop = {.isDirectory = true};
    uint32_t         seed = 1;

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
    volume.table.offset = 0xFFFFFFFF;
    CHECK(FATReadDir(&volume, &loop, entries, 10) == 0);

    // The table can't be read
    drive.badSector     = (fat.tables - drive.disk) / 512;
    volume.table.offset = 0xFFFFFFFF;
    CHECK(FATReadDir(&volume, &loop, entries, 10) == -1);
    drive.badSector = NO_SECTOR;

    // Other file systems have an empty or an invalid boot sector
    SELECT("usb0:", runScriptFromHDD(NULL));
    CHECK(contains(menusShown, "<usb0:\\>"));
    memset(&fat.start[11], 0, 53);
    memcpy(&fat.start[3], "EXFAT   ", 8);
    SELECT("usb0:", runScriptFromHDD(NULL));
    CHECK(contains(screen, "No readable FAT, exFAT or FATX"));
    unplug(0);

    // Anything can be in there. It has to stop, without going past the end of anything.
    for (int i = 0; i < 3000; i++) {
        const FATLayout* layout = &fatLayouts[i % (sizeof(fatLayouts) / sizeof(fatLayouts[0]))];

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
                    readFile(&volume, &entries[j], data);
                }
            }
            FATWriteFile(&volume, &volume.root, "damaged file.bin", expected, 5000);
        }
    }
    unplug(0);
}

// Files written piece by piece, moved and dated

static uint32_t getTableEntry(uint32_t cluster) {
    const uint8_t* table = &fat.tables[fat.layout->activeTable * fat.tableSize];

    if (fat.layout->bits == 12) {
        const uint8_t* entry = &table[cluster * 3 / 2];
        return (entry[0] | entry[1] << 8) >> (cluster & 1 ? 4 : 0) & 0xFFF;
    }
    if (fat.layout->bits == 16) {
        return table[cluster * 2] | table[cluster * 2 + 1] << 8;
    }
    return (table[cluster * 4] | table[cluster * 4 + 1] << 8 | table[cluster * 4 + 2] << 16 | (uint32_t)table[cluster * 4 + 3] << 24) & 0x0FFFFFFF;
}

static uint8_t  usedClusters[DISK_SIZE / 512];
static uint32_t usedCount;
static bool     isDamaged, hasTooMany;

static void     useCluster(uint32_t cluster) {
    if (cluster < 2 || cluster >= fat.clusterCount + 2 || usedClusters[cluster]) {
        isDamaged = true;
        return;
    }
    usedClusters[cluster] = 1;
    usedCount++;
}

static void checkClusters(const DirEntry* file) {
    const uint32_t needed  = (file->size + fat.clusterSize - 1) / fat.clusterSize;
    uint32_t       cluster = file->start, count = 0;

    if (file->isContiguous) {
        for (; count < needed; count++) {
            useCluster(cluster + count);
        }
        return;
    }
    while (cluster != 0 && isDamaged == false) {
        const uint32_t next = getTableEntry(cluster);

        useCluster(cluster);
        count++;
        if (next >= (fat.layout->bits == 12 ? 0xFF8 : fat.layout->bits == 16 ? 0xFFF8
                                                                             : 0x0FFFFFF8)) {
            break;
        }
        cluster   = next;
        isDamaged = isDamaged || next == 0;
    }
    if (file->isDirectory == false || (fat.layout->bits == EXFAT && file->size != 0)) { // The root doesn't have a size
        isDamaged  = isDamaged || count < needed;
        hasTooMany = hasTooMany || count > needed;
    }
}

static void checkUsbFolder(FATVolume* volume, const DirEntry* folder, const DirEntry* parent) {
    DirEntry* entries = malloc(1000 * sizeof(DirEntry));
    const int count   = FATReadDir(volume, folder, entries, 1000);

    if (folder->start != 0) {
        checkClusters(folder);
    }
    if (fat.layout->bits != EXFAT && parent != NULL && isDamaged == false) {
        const uint8_t* dots = fatCluster(folder->start);

        isDamaged           = dots[0] != '.' || dots[32] != '.' || dots[33] != '.' || (dots[26] | dots[27] << 8) != folder->start ||
                    (dots[58] | dots[59] << 8) != (parent->start == volume->root.start ? 0 : parent->start);
    }
    isDamaged = isDamaged || count < 0 || count == 1000;
    for (int i = 0; i < count && isDamaged == false; i++) {
        if (entries[i].isDirectory) {
            checkUsbFolder(volume, &entries[i], folder);
        } else {
            checkClusters(&entries[i]);
        }
    }
    free(entries);
}

// Each cluster belongs to one file. Lost space: used by none, or too many for the size of a file.
static bool isFreeSpaceRight(FATVolume* volume) {
    uint64_t size;

    return volume->isReadOnly || (FATGetFreeSpace(volume, 0xffffffff, &size) == 1 && size == (uint64_t)(fat.clusterCount - countUsedClusters()) * fat.clusterSize);
}

static bool isVolumeValid(FATVolume* volume, bool allowLostSpace) {
    memset(usedClusters, 0, sizeof(usedClusters));
    usedCount          = 0;
    isDamaged          = false;
    hasTooMany         = false;
    volume->showHidden = true;
    if (fat.layout->bits == EXFAT) {
        for (uint32_t i = 0; i < (fat.clusterCount + 7) / 8; i += fat.clusterSize) {
            useCluster(2 + i / fat.clusterSize);
        }
    }
    checkUsbFolder(volume, &volume->root, NULL);
    if (isDamaged) {
        return false;
    }
    return allowLostSpace ? countUsedClusters() >= usedCount : countUsedClusters() == usedCount && hasTooMany == false && areTablesFine() && isFreeSpaceRight(volume);
}

// Only what a new drive has
static void fillEmpty(void) {
    static uint8_t root[32 * 32];

    memset(root, 0, sizeof(root));
    if (fat.layout->bits == EXFAT) {
        root[0]  = 0x83;
        root[32] = 0x81;
        put32(&root[32 + 20], 2);
        put32(&root[32 + 24], (fat.clusterCount + 7) / 8);
        put32(&fat.start[96], storeData(root, 64));
    } else if (fat.layout->bits == 32) {
        put32(&fat.start[44], storeData(root, 64));
    }
    if (fat.layout->activeTable == 0 && fat.layout->bits != EXFAT) {
        memcpy(&fat.tables[fat.tableSize], fat.tables, fat.tableSize);
    }
}

static bool isSame(FATVolume* volume, const DirEntry* folder, const char* name, const uint8_t* from, uint32_t size) {
    DirEntry file;

    memset(data, 0xEE, sizeof(data));
    return FATFind(volume, folder, name, &file) == 1 && file.isDirectory == false && file.size == size && readFile(volume, &file, data) && memcmp(data, from, size) == 0;
}

static bool appendAll(FATNewFile* file, const uint8_t* from, uint32_t size) {
    for (uint32_t done = 0; done < size; done += 16000) {
        if (FATAppend(file, &from[done], size - done < 16000 ? size - done : 16000) == false) {
            return false;
        }
    }
    return true;
}

static bool writePieces(FATVolume* volume, const DirEntry* folder, const char* name, const uint8_t* from, uint32_t size) {
    FATNewFile file;

    if (FATStartFile(volume, folder, name, &file) == false) {
        return false;
    }
    if (appendAll(&file, from, size) == false) {
        FATCancelFile(&file);
        return false;
    }
    return FATFinishFile(&file);
}

static void testFreeSpace(void) {
    static FATVolume volume;
    FATNewFile       file;
    DirEntry         entry;
    uint64_t         size;
    char             name[20];
    int              calls, result, infoCount = 0;

    startTest("USB drives: free space");
    resetXbox(MODCHIP_ID_V1, false);
    for (int i = 0; i < sizeof(fatLayouts) / sizeof(fatLayouts[0]); i++) {
        for (int hasInfo = 0; hasInfo < 2; hasInfo++) {
            formatFAT(&fatLayouts[i]);
            fillEmpty();
            plug(0);
            CHECK(openFAT(&volume));
            if (volume.isReadOnly) {
                CHECK(FATGetFreeSpace(&volume, 100, &size) == -1);
                unplug(0);
                break;
            }
            if (hasInfo == 0) {
                volume.infoAddress = 0;
            } else if (fatLayouts[i].bits == 32) {
                // The number that a PC stored, in the second sector
                uint8_t info[512] = {0};

                put32(&info[0], 0x41615252);
                put32(&info[484], 0x61417272);
                put32(&info[488], fat.clusterCount - countUsedClusters());
                put32(&info[492], 0xFFFFFFFF);
                volume.infoAddress = volume.address + fatLayouts[i].sectorSize;
                CHECK(UsbStorageWriteBytes(0, volume.infoAddress, sizeof(info), info) == 0);
                CHECK(FATGetFreeSpace(&volume, 0, &size) == 1 && isFreeSpaceRight(&volume)); // Nothing to count
                volume.nextUncounted = 0;
                infoCount++;
            }

            // Files are written and deleted while it's counted. One isn't complete yet.
            CHECK(FATStartFile(&volume, &volume.root, "slow.bin", &file) && appendAll(&file, expected, 100000));
            for (calls = 0; calls < 100000 && (result = FATGetFreeSpace(&volume, 40, &size)) == 0; calls++) {
                sprintf(name, "%d.bin", calls % 10);
                if (calls < 60 && FATFind(&volume, &volume.root, name, &entry) == 0) {
                    CHECK(FATWriteFile(&volume, &volume.root, name, expected, 1 + calls * 100));
                }
                sprintf(name, "%d.bin", (calls * 7) % 10);
                if (calls % 3 == 0 && FATFind(&volume, &volume.root, name, &entry) == 1) {
                    CHECK(FATDelete(&volume, &volume.root, &entry));
                }
            }
            CHECK(result == 1 && (calls > 0 || fat.clusterCount <= 320) && appendAll(&file, expected, 100000) && FATFinishFile(&file));
            CHECK(isFreeSpaceRight(&volume) && (hasInfo == 0 || isVolumeValid(&volume, false)));

            // Changes were lost
            volume.table.losses++;
            volume.freeCount++;
            CHECK(isFreeSpaceRight(&volume));
            drive.unplugAfter = 0;
            unplug(0);
            CHECK(openFAT(&volume) == false);
        }
    }
    CHECK(infoCount > 0);
}

static void testPieces(void) {
    static const uint32_t sizes[] = {0, 1, 512, 4095, 16384, 65535, 65536, 65537, 150000};
    static FATVolume      volume;
    FATNewFile            files[3];
    DirEntry              folder, entry, other;
    FilePosition          position;
    uint8_t               part[100];
    char                  name[FAT_WRITE_NAME_MAX + 2];

    startTest("USB drives: files written piece by piece");
    resetXbox(MODCHIP_ID_V1, false);
    for (int i = 0; i < sizeof(fatLayouts) / sizeof(fatLayouts[0]); i++) {
        formatFAT(&fatLayouts[i]);
        fillEmpty();
        plug(0);
        CHECK(openFAT(&volume) && isVolumeValid(&volume, false));
        CHECK(FATMakeDir(&volume, &volume.root, "A folder", &folder));

        for (int j = 0; j < sizeof(sizes) / sizeof(sizes[0]); j++) {
            const uint32_t size = sizes[j];

            // Two at once, the first one replaces the one of the last time
            CHECK(FATStartFile(&volume, &volume.root, "a.bin", &files[0]) && FATStartFile(&volume, &folder, "second long name.bin", &files[1]));
            for (uint32_t done = 0; done < size; done += 7000) {
                const uint32_t length = size - done < 7000 ? size - done : 7000;

                CHECK(FATAppend(&files[0], &expected[done], length) && FATAppend(&files[1], &expected[done + 1], length));
            }
            CHECK(j == 0 || isSame(&volume, &volume.root, "A.BIN", expected, sizes[j - 1])); // Still there
            CHECK(FATMakeDir(&volume, &folder, "new", &other) && FATWriteFile(&volume, &other, "c.bin", expected, 20000));
            CHECK(FATFinishFile(&files[0]) && isSame(&volume, &volume.root, "a.bin", expected, size));
            CHECK(FATFind(&volume, &other, "c.bin", &entry) == 1 && FATDelete(&volume, &other, &entry));
            CHECK(fatLayouts[i].bits != EXFAT || (fat.start[106] & 2) != 0); // Not done yet
            CHECK(FATFinishFile(&files[1]) && isSame(&volume, &folder, "second long name.bin", &expected[1], size));
            CHECK(isVolumeValid(&volume, false));

            // Cancelled
            CHECK(FATStartFile(&volume, &volume.root, "a.bin", &files[0]) && appendAll(&files[0], &expected[5], 100000));
            FATCancelFile(&files[0]);
            CHECK(isSame(&volume, &volume.root, "a.bin", expected, size) && isVolumeValid(&volume, false));

            // Continued, twice
            for (int k = 0; k < 2; k++) {
                const uint32_t more = k == 0 ? 3000 : sizes[sizeof(sizes) / sizeof(sizes[0]) - 1 - j];

                CHECK(FATFind(&volume, &volume.root, "a.bin", &entry) == 1 && FATContinueFile(&volume, &volume.root, &entry, &files[0]));
                CHECK(appendAll(&files[0], &expected[entry.size], more) && isSame(&volume, &volume.root, "a.bin", expected, entry.size));
                CHECK(FATFinishFile(&files[0]) && isSame(&volume, &volume.root, "a.bin", expected, entry.size + more) && isVolumeValid(&volume, false));
            }
            CHECK(FATFind(&volume, &volume.root, "a.bin", &entry) == 1);
            for (uint32_t offset = 0; offset + sizeof(part) <= entry.size; offset += 1531) {
                CHECK(FATSeek(&volume, &entry, &position, offset) && FATReadNext(&volume, &entry, &position, part, sizeof(part)) && memcmp(part, &expected[offset], sizeof(part)) == 0);
            }
            CHECK(FATSeek(&volume, &entry, &position, entry.size) && FATSeek(&volume, &entry, &position, entry.size + 1) == false);
            CHECK(writePieces(&volume, &volume.root, "a.bin", expected, size) && isVolumeValid(&volume, false)); // Shorter again
        }

        // What can't be used
        memset(name, 'n', sizeof(name));
        name[FAT_WRITE_NAME_MAX + 1] = '\0';
        CHECK(FATStartFile(&volume, &volume.root, name, &files[0]) == false && FATStartFile(&volume, &volume.root, "a?b", &files[0]) == false);
        name[FAT_WRITE_NAME_MAX] = '\0';
        CHECK(writePieces(&volume, &volume.root, name, expected, 10) && isSame(&volume, &volume.root, name, expected, 10));
        CHECK(FATStartFile(&volume, &volume.root, "a folder", &files[0]) && FATFinishFile(&files[0]) == false);
        CHECK(FATContinueFile(&volume, &volume.root, &folder, &files[0]) == false);
        CHECK(FATFind(&volume, &volume.root, "a.bin", &entry) == 1 && FATContinueFile(&volume, &volume.root, &entry, &files[0]) && FATAppend(&files[0], expected, 9));
        CHECK(writePieces(&volume, &volume.root, "a.bin", expected, 777) && FATFinishFile(&files[0]) == false); // It's another one now
        CHECK(isSame(&volume, &volume.root, "a.bin", expected, 777) && isVolumeValid(&volume, false));

        // Until it's full. The others can still be finished.
        CHECK(FATStartFile(&volume, &volume.root, "d.bin", &files[0]) && FATStartFile(&volume, &volume.root, "e.bin", &files[1]) && appendAll(&files[1], expected, 70000));
        while (FATAppend(&files[0], expected, 10000))
            ;
        CHECK(files[0].size > 1000000);
        FATCancelFile(&files[0]);
        CHECK(FATFinishFile(&files[1]) && isSame(&volume, &volume.root, "e.bin", expected, 70000) && FATFind(&volume, &volume.root, "d.bin", &entry) == 0);
        CHECK(isVolumeValid(&volume, false) && drive.gapUses == 0);
        unplug(0);
    }

    // exFAT files that aren't chained: those that a PC writes
    startTest("USB drives: exFAT files from a PC that are continued");
    for (int i = 0; i < sizeof(fatLayouts) / sizeof(fatLayouts[0]); i++) {
        if (fatLayouts[i].bits != EXFAT) {
            continue;
        }
        for (int j = 0; j < 40; j++) { // Its entries are at another place each time, also across two sectors
            const uint32_t size = 20000 + j * 100;
            uint8_t*       root;
            uint32_t       index = 2, start;

            formatFAT(&fatLayouts[i]);
            fillEmpty();
            root  = fatCluster((fat.start[96] | fat.start[97] << 8));
            start = storeContiguous(expected, size);
            for (int k = 0; k < j % (fat.clusterSize / 32 - 10); k++) {
                root[index++ * 32] = 0x05; // Deleted
            }
            addExFATEntry(root, index, "one piece.bin", 0x20, 3, start, size, size);
            plug(0);
            CHECK(openFAT(&volume) && isVolumeValid(&volume, false) && FATFind(&volume, &volume.root, "one piece.bin", &entry) == 1 && entry.isContiguous);
            CHECK(FATSeek(&volume, &entry, &position, 15000) && FATReadNext(&volume, &entry, &position, part, sizeof(part)) && memcmp(part, &expected[15000], sizeof(part)) == 0);
            CHECK(FATContinueFile(&volume, &volume.root, &entry, &files[0]) && appendAll(&files[0], &expected[size], 50000) && FATFinishFile(&files[0]));
            CHECK(isSame(&volume, &volume.root, "one piece.bin", expected, size + 50000) && isVolumeValid(&volume, false));
            CHECK(writePieces(&volume, &volume.root, "one piece.bin", &expected[3], 30000) && isVolumeValid(&volume, false));
            unplug(0);
        }
    }
}

static void plugAgain(void) {
    drive.unplugged   = false;
    drive.unplugAfter = 0;
    drive.phase       = PHASE_COMMAND;
    drive.halted[0] = drive.halted[1] = false;
    plug(0);
}

// exFAT stores the size of a folder in the one it's in. Old copies of a DirEntry have to work too.
static void testGrowingFolders(void) {
    static FATVolume volume;
    const FileSource nothing = {0};
    DirEntry         outside, folder, oldFolder, entry, old;
    FATNewFile       file;
    char             name[40];

    startTest("USB drives: exFAT folders that grow");
    resetXbox(MODCHIP_ID_V1, false);
    for (int i = 0; i < sizeof(fatLayouts) / sizeof(fatLayouts[0]); i++) {
        for (int isFromPC = 0; isFromPC < 2 && fatLayouts[i].bits == EXFAT; isFromPC++) {
            uint32_t used, perCluster;

            formatFAT(&fatLayouts[i]);
            fillEmpty();
            perCluster = fat.clusterSize / 32;
            if (isFromPC) { // Two clusters, not chained, in a folder that isn't chained either
                static uint8_t empty[32768];
                const uint32_t inner = storeContiguous(empty, 2 * fat.clusterSize), outer = storeContiguous(empty, fat.clusterSize);

                addExFATEntry(fatCluster(outer), 0, "folder", 0x10, 3, inner, 2 * fat.clusterSize, 2 * fat.clusterSize);
                addExFATEntry(fatCluster(fat.start[96] | fat.start[97] << 8), 2, "outside", 0x10, 3, outer, fat.clusterSize, fat.clusterSize);
            }
            plug(0);
            CHECK(openFAT(&volume) && isVolumeValid(&volume, false));
            CHECK(FATMakeDir(&volume, &volume.root, "outside", &outside) && FATMakeDir(&volume, &outside, "folder", &folder));
            CHECK(outside.isContiguous == isFromPC && folder.isContiguous == isFromPC);
            used      = countUsedClusters();
            oldFolder = folder;

            // It grows while a file is being written to it. All with the DirEntry from before.
            CHECK(FATStartFile(&volume, &folder, "slow.bin", &file) && appendAll(&file, expected, 70000));
            for (int j = 0; j < 300; j++) {
                sprintf(name, "some name for file %d.bin", j);
                CHECK(FATWriteFile(&volume, &folder, name, &expected[j], 1 + j % 7));
            }
            CHECK(FATFinishFile(&file) && isSame(&volume, &folder, "slow.bin", expected, 70000) && isVolumeValid(&volume, false));
            CHECK(FATWriteFile(&volume, &folder, "some name for file 299.bin", expected, 1) == false);
            for (int j = 0; j < 300; j++) {
                sprintf(name, "some name for file %d.bin", j);
                CHECK(isSame(&volume, &folder, name, &expected[j], 1 + j % 7));
            }
            CHECK(FATFind(&volume, &outside, "folder", &folder) == 1 && folder.size >= (300 * 4 + 3) * 32 && folder.size % fat.clusterSize == 0);

            // The one it's in grows too
            for (int j = 0; j < perCluster; j++) {
                sprintf(name, "%d", j);
                if (j % 50 == 0) {
                    CHECK(FATMakeDir(&volume, &outside, name, &entry) && FATWriteFile(&volume, &entry, "file", expected, 100));
                } else {
                    CHECK(FATWriteFileFrom(&volume, &outside, name, &nothing, 0));
                }
            }
            CHECK(isVolumeValid(&volume, false));

            // Not empty, whatever the old one says
            CHECK(FATDelete(&volume, &outside, &oldFolder) == false);
            CHECK(FATFind(&volume, &oldFolder, "some name for file 150.bin", &entry) == 1 && FATDelete(&volume, &oldFolder, &entry));
            for (int j = 0; j < 300; j++) {
                sprintf(name, "some name for file %d.bin", j);
                CHECK(j == 150 || (FATFind(&volume, &oldFolder, name, &entry) == 1 && FATDelete(&volume, &oldFolder, &entry)));
            }
            CHECK(FATDelete(&volume, &outside, &oldFolder) == false && FATFind(&volume, &oldFolder, "slow.bin", &entry) == 1 && FATDelete(&volume, &oldFolder, &entry));
            for (int j = 0; j < perCluster; j++) {
                sprintf(name, "%d", j);
                CHECK(FATFind(&volume, &outside, name, &old) == 1);
                CHECK(j % 50 != 0 || (FATFind(&volume, &old, "file", &entry) == 1 && FATDelete(&volume, &old, &entry)));
                CHECK(FATDelete(&volume, &outside, &old));
            }
            CHECK(isVolumeValid(&volume, false) && FATDelete(&volume, &outside, &oldFolder) && FATDelete(&volume, &volume.root, &outside));
            CHECK(isVolumeValid(&volume, false) && countUsedClusters() == used - (isFromPC ? 3 : 2) && drive.gapUses == 0);
            unplug(0);
        }
    }
}

// Unplugged at each step
static void testUnpluggedWhileGrowing(void) {
    static const int layouts[] = {9, 10, 11, 16};
    static FATVolume volume;
    char             name[40];

    startTest("USB drives: unplugged while a folder grows");
    resetXbox(MODCHIP_ID_V1, false);
    for (int i = 0; i < 2 * sizeof(layouts) / sizeof(layouts[0]); i++) {
        const bool isFromPC = i % 2;
        uint32_t   steps, count, notGrown = 0, hadTooMany = 0;
        DirEntry   folder;

        formatFAT(&fatLayouts[layouts[i / 2]]);
        fillEmpty();
        if (isFromPC) {
            static uint8_t empty[32768];
            uint8_t*       root = fatCluster(fat.start[96] | fat.start[97] << 8);

            addExFATEntry(root, 2, "folder", 0x10, 3, storeContiguous(empty, 2 * fat.clusterSize), 2 * fat.clusterSize, 2 * fat.clusterSize);
        }
        plug(0);
        CHECK(openFAT(&volume) && FATMakeDir(&volume, &volume.root, "folder", &folder));
        count = (isFromPC ? 2 : 1) * fat.clusterSize / 32 / 4; // It's full
        for (int j = 0; j < count; j++) {
            sprintf(name, "some name for file %d.bin", j);
            CHECK(FATWriteFile(&volume, &folder, name, &expected[j], 10));
        }
        CHECK(FATFind(&volume, &volume.root, "folder", &folder) == 1 && folder.isContiguous == isFromPC && folder.size == count * 4 * 32);
        unplug(0);
        memcpy(original, drive.disk, sizeof(original));

        for (steps = 1; steps < 1000; steps++) {
            bool     isWritten, isDone, wasTooMany;
            DirEntry current;

            memcpy(drive.disk, original, sizeof(original));
            plugAgain();
            CHECK(openFAT(&volume));
            drive.unplugAfter = steps;
            isWritten         = writePieces(&volume, &folder, "one more file.bin", expected, 5000);
            isDone            = drive.unplugged == false;
            unplug(0);

            plugAgain();
            CHECK(openFAT(&volume) && isVolumeValid(&volume, true) && FATFind(&volume, &volume.root, "folder", &current) == 1);
            wasTooMany = hasTooMany;
            hadTooMany += wasTooMany;
            notGrown += current.size == folder.size;
            CHECK(isWritten == false || isSame(&volume, &current, "one more file.bin", expected, 5000));
            for (int j = 0; j < count; j++) {
                sprintf(name, "some name for file %d.bin", j);
                CHECK(isSame(&volume, &current, name, &expected[j], 10));
            }

            // The size is right once something is written there
            CHECK(FATWriteFile(&volume, &current, "last.bin", expected, 3000) && isVolumeValid(&volume, true) && hasTooMany == false);
            CHECK(FATFind(&volume, &volume.root, "folder", &current) == 1 && current.size == folder.size + fat.clusterSize && isSame(&volume, &current, "last.bin", expected, 3000));
            unplug(0);
            if (isDone) {
                CHECK(isWritten);
                break;
            }
        }
        CHECK(steps < 1000 && notGrown > 3 && notGrown < steps && (isFromPC || hadTooMany > 0));
    }
}

static void testMovesAndDates(void) {
    static FATVolume volume;
    DirEntry         folder, other, entry, old;
    char             name[40];

    startTest("USB drives: moving, renaming and dates");
    resetXbox(MODCHIP_ID_V1, false);
    for (int i = 0; i < sizeof(fatLayouts) / sizeof(fatLayouts[0]); i++) {
        formatFAT(&fatLayouts[i]);
        fillEmpty();
        plug(0);
        CHECK(openFAT(&volume) && FATMakeDir(&volume, &volume.root, "Folder", &folder) && FATMakeDir(&volume, &volume.root, "Another folder", &other));
        CHECK(FATWriteFile(&volume, &folder, "A file with a name.bin", expected, 40000) && FATFind(&volume, &folder, "a file with a name.bin", &entry) == 1);
        CHECK(entry.date == (1 << 5 | 1) && entry.time == 0);
        CHECK(FATSetDate(&volume, &folder, &entry, 26 << 9 | 12 << 5 | 29, 0x5678) && FATFind(&volume, &folder, "A file with a name.bin", &entry) == 1);
        CHECK(entry.date == (26 << 9 | 12 << 5 | 29) && entry.time == 0x5678);
        CHECK(FATSetDate(&volume, &folder, &entry, 0xFFFF, 0) == false); // FAT ends in 2107
        old = entry;

        CHECK(FATMove(&volume, &folder, &entry, &folder, "a.b") && FATFind(&volume, &folder, "A.B", &entry) == 1 && strcmp(entry.name, "a.b") == 0);
        CHECK(FATMove(&volume, &folder, &entry, &folder, "A.B") && FATFind(&volume, &folder, "a.b", &entry) == 1 && strcmp(entry.name, "A.B") == 0); // Only the case
        CHECK(FATMove(&volume, &folder, &entry, &other, "Somewhere else, with a longer name.bin") && FATFind(&volume, &folder, "a.b", &entry) == 0);
        CHECK(isSame(&volume, &other, "somewhere else, with a longer name.bin", expected, 40000));
        CHECK(FATFind(&volume, &other, "somewhere else, with a longer name.bin", &entry) == 1 && entry.start == old.start && entry.date == old.date && entry.time == old.time);
        CHECK(isVolumeValid(&volume, false));

        // Never replaces something
        CHECK(FATWriteFile(&volume, &folder, "b.bin", expected, 500) && FATMove(&volume, &other, &entry, &folder, "B.BIN") == false);
        CHECK(FATMove(&volume, &other, &entry, &other, "no/slash") == false && FATMove(&volume, &volume.root, &folder, &folder, "itself") == false);
        CHECK(isSame(&volume, &folder, "b.bin", expected, 500) && isSame(&volume, &other, entry.name, expected, 40000));

        // Folders, with what's in them
        CHECK(FATMove(&volume, &volume.root, &folder, &other, "Moved folder") && isVolumeValid(&volume, false));
        CHECK(FATFind(&volume, &volume.root, "Folder", &entry) == 0 && FATFind(&volume, &other, "moved folder", &folder) == 1 && isSame(&volume, &folder, "b.bin", expected, 500));
        CHECK(FATMove(&volume, &other, &folder, &volume.root, "Back") && isVolumeValid(&volume, false) && FATFind(&volume, &volume.root, "back", &folder) == 1);

        // Until the new folder has to grow
        for (int j = 0; j < 200; j++) {
            sprintf(name, "a longer name for file %d.bin", j);
            CHECK(FATWriteFile(&volume, &volume.root, "tmp", expected, 1) && FATFind(&volume, &volume.root, "tmp", &entry) == 1);
            CHECK(FATMove(&volume, &volume.root, &entry, &folder, name));
        }
        CHECK(isVolumeValid(&volume, false) && isSame(&volume, &folder, "a longer name for file 1.bin", expected, 1));
        unplug(0);
    }
}

// Unplugged at each step. There's always the old version or the new one.
static void testUnpluggedWhileChanging(void) {
    static const int layouts[] = {1, 2, 4, 9, 10, 11, 13, 16};
    static FATVolume volume;

    startTest("USB drives: unplugged while files are replaced, continued, moved and dated");
    resetXbox(MODCHIP_ID_V1, false);
    for (int i = 0; i < sizeof(layouts) / sizeof(layouts[0]); i++) {
        for (int change = 0; change < 4; change++) {
            uint32_t steps, oldOnes = 0, newOnes = 0, hadTooMany = 0;
            DirEntry folder;

            formatFAT(&fatLayouts[layouts[i]]);
            fillEmpty();
            plug(0);
            CHECK(openFAT(&volume) && FATMakeDir(&volume, &volume.root, "folder", &folder));
            for (int j = 0; j < 2 * i; j++) { // The entries aren't always at the same place
                char name[8];

                sprintf(name, "%d", j);
                CHECK(FATWriteFile(&volume, &volume.root, name, expected, 1));
            }
            CHECK(FATWriteFile(&volume, &volume.root, "the file.bin", expected, 30000) && FATWriteFile(&volume, &volume.root, "other.bin", expected, 30000));
            unplug(0);
            memcpy(original, drive.disk, sizeof(original));

            for (steps = 1; steps < 3000; steps++) {
                FATNewFile file;
                DirEntry   entry;
                bool       isChanged = false, isOld, isNew, isDone;

                memcpy(drive.disk, original, sizeof(original));
                plugAgain();
                CHECK(openFAT(&volume) && FATFind(&volume, &volume.root, "the file.bin", &entry) == 1);
                drive.unplugAfter = steps;
                switch (change) {
                case 0:
                    isChanged = writePieces(&volume, &volume.root, "the file.bin", &expected[1], 80000);
                    break;
                case 1:
                    if (FATContinueFile(&volume, &volume.root, &entry, &file)) {
                        if (appendAll(&file, &expected[30000], 80000)) {
                            isChanged = FATFinishFile(&file);
                        } else {
                            FATCancelFile(&file);
                        }
                    }
                    break;
                case 2:
                    isChanged = FATMove(&volume, &volume.root, &entry, &folder, "with another name.bin");
                    break;
                case 3:
                    isChanged = FATSetDate(&volume, &volume.root, &entry, 0x1234, 0x5678);
                    break;
                }
                CHECK(volume.changing == 0);
                isDone = drive.unplugged == false;
                unplug(0);

                plugAgain();
                CHECK(openFAT(&volume) && isSame(&volume, &volume.root, "other.bin", expected, 30000));
                isOld = isSame(&volume, &volume.root, "the file.bin", expected, 30000);
                switch (change) {
                case 0:
                    isNew = isSame(&volume, &volume.root, "the file.bin", &expected[1], 80000);
                    break;
                case 1:
                    isNew = isSame(&volume, &volume.root, "the file.bin", expected, 110000);
                    break;
                case 2:
                    isNew = isSame(&volume, &folder, "with another name.bin", expected, 30000);
                    break;
                default:
                    isNew = FATFind(&volume, &volume.root, "the file.bin", &entry) == 1 && entry.date == 0x1234 && entry.time == 0x5678;
                    CHECK(isOld);
                    break;
                }
                CHECK((isOld || isNew) && (isChanged == false || isNew));
                CHECK((change == 2 && isOld && isNew) || isVolumeValid(&volume, true)); // Being in both folders isn't valid
                if (change == 1) {                                                      // Continued again, what was too much is free again
                    const bool wasTooMany = hasTooMany;

                    hadTooMany += wasTooMany;
                    CHECK(FATFind(&volume, &volume.root, "the file.bin", &entry) == 1 && FATContinueFile(&volume, &volume.root, &entry, &file));
                    CHECK(appendAll(&file, &expected[entry.size], 40000) && FATFinishFile(&file));
                    CHECK(isSame(&volume, &volume.root, "the file.bin", expected, entry.size + 40000) && isVolumeValid(&volume, true) && hasTooMany == false);
                    CHECK(wasTooMany == false || countUsedClusters() == usedCount);
                }
                oldOnes += isNew == false;
                newOnes += isNew;
                unplug(0);
                if (isDone) {
                    CHECK(isChanged && isNew);
                    break;
                }
            }
            CHECK(steps < 3000 && oldOnes > 3 && newOnes > 0 && (change != 1 || hadTooMany > 0));
        }
    }

    // A file that is still being written must not use what another one lost
    startTest("USB drives: write errors with several files");
    formatFAT(&fatLayouts[2]);
    fillEmpty();
    plug(0);
    for (int i = 0; i < 40; i++) {
        FATNewFile files[2];
        DirEntry   folder;

        CHECK(openFAT(&volume) && FATStartFile(&volume, &volume.root, "a.bin", &files[0]) && appendAll(&files[0], expected, 70000));
        drive.badSector = i; // Writing the tables or the folder fails
        FATMakeDir(&volume, &volume.root, "folder", &folder);
        drive.badSector = NO_SECTOR;
        CHECK(FATStartFile(&volume, &volume.root, "b.bin", &files[1]) && appendAll(&files[1], &expected[1], 200000));
        if (appendAll(&files[0], &expected[70000], 100000)) {
            FATFinishFile(&files[0]);
        } else {
            FATCancelFile(&files[0]);
        }
        CHECK(FATFinishFile(&files[1]) && isSame(&volume, &volume.root, "b.bin", &expected[1], 200000));
        CHECK(FATFind(&volume, &volume.root, "a.bin", &folder) == 0 || isSame(&volume, &volume.root, "a.bin", expected, 170000));
        CHECK(isVolumeValid(&volume, true));
        formatFAT(&fatLayouts[2]);
        fillEmpty();
    }
    unplug(0);
}

// For the tests of the FTP server

void plugUsbDrive(UsbFormat format) {
    static const int layouts[] = {[USB_FAT12] = 1, [USB_FAT16] = 3, [USB_FAT32] = 5, [USB_EXFAT] = 10};

    if (driver == NULL) {
        UsbStorageInit();
    }
    if (format >= USB_FATX) {
        newDrive(format == USB_FATX ? 0x42 : 6);
        memset(drive.disk, 0, sizeof(drive.disk));
        drive.lastSector = DISK_SIZE / 512 - 1;
        if (format == USB_FATX) {
            put32(&drive.disk[0], FATX_PARTITION_MAGIC);
            put32(&drive.disk[8], 32); // Sectors in a cluster
            put32(&drive.disk[12], 1); // Copies of the table
            put16(&drive.disk[4096], 0xFFF8);
            put16(&drive.disk[4096 + 2], 0xFFFF);
            memset(&drive.disk[8192], 0xFF, 16384);
        }
    } else {
        formatFAT(&fatLayouts[layouts[format]]);
        fillEmpty();
    }
    plugAgain();
}

void replugUsbDrive(void) {
    plugAgain();
}

void unplugUsbDrive(void) {
    unplug(0);
}

void failUsbDrive(uint32_t transfers) {
    drive.unplugAfter = transfers;
}

bool isUsbDriveValid(bool allowLostSpace) {
    static FATVolume volume;

    return openFAT(&volume) && isVolumeValid(&volume, allowLostSpace);
}

uint64_t countUsbFreeSpace(UsbFormat format) {
    uint64_t size = 0;

    if (format != USB_FATX) {
        return (uint64_t)(fat.clusterCount - countUsedClusters()) * fat.clusterSize;
    }
    for (int i = 1; 8192 + i * 16384 <= DISK_SIZE; i++) {
        size += drive.disk[4096 + 2 * i] == 0 && drive.disk[4096 + 2 * i + 1] == 0 ? 16384 : 0;
    }
    return size;
}

void addUsbFile(const char* name, uint32_t size) {
    uint8_t* root  = fat.layout->bits == 32 ? fatCluster(fat.start[44] | fat.start[45] << 8) : fatCluster(fat.start[96] | fat.start[97] << 8);
    uint32_t index = 0;

    while (root[index * 32] != 0) {
        index++;
    }
    if (fat.layout->bits == EXFAT) {
        addExFATEntry(root, index, name, 0x20, 3, 100, size, size);
    } else {
        char shortName[12];

        sprintf(shortName, "SHORT%u~1BIN", index);
        shortName[8] = '1';
        memcpy(&shortName[8], "BIN", 3);
        index = addLongName(root, index, name, shortName);
        addFATEntry(root, index, shortName, 0x20, 100, size);
    }
}

void testUsbStorage(void) {
    UsbStorageInit();
    testUse();
    testBigDrives();
    testRefusals();
    testFaults();
    testMemoryUnit();
    testPlugging();
    testBrowser();
    testFAT();
    testWriting();
    testUnpluggedWhileWriting();
    testExplorer();
    testUnpluggedWhileDeleting();
    testPieces();
    testFreeSpace();
    testMovesAndDates();
    testGrowingFolders();
    testUnpluggedWhileGrowing();
    testUnpluggedWhileChanging();
    testGPT();
    testDamagedFAT();
    CHECK(!isLocked);
}
