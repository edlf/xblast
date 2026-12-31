// SPDX-License-Identifier: GPL-2.0-or-later

#include "fakeDrive.h"
#include "host.h"
#include "string.h"
#include "tests.h"

#define STATUS_BUSY  0x80
#define STATUS_READY 0x50
#define STATUS_DATA  0x08
#define STATUS_ERROR 0x01

#define ERROR_ABORTED 0x04

FakeDrive               drives[2];

// The registers are shared by both drives. Each of these four remembers two values, for 48 bits commands.
static uint8_t          sectorCount[2], lbaLow[2], lbaMid[2], lbaHigh[2]; // 0 is the last one that was written
static uint8_t          feature, device, status, error;
static int              busyReads;
static const FakeDrive* hangingDrive;

// Data being sent or received, a block at a time
static uint8_t          command;
static uint8_t          data[256 * 512];
static uint32_t         dataSize, dataPosition, blockSize;
static bool             isReceiving;

// The part of the controller that does the UDMA transfers
static uint8_t          busMasterCommand, busMasterStatus, control;
static uint32_t         busMasterTable;
static bool             isUDMAWaiting;   // The drive waits for the controller
static bool             isAfterReset[2]; // An ATAPI drive has no status then

static uint16_t         word(const char* text, int index) {
    return (text[index * 2] << 8) | text[index * 2 + 1];
}

void resetDrives(void) {
    udmaTimings[0] = udmaTimings[1] = 0xC0;
    memset(drives, 0, sizeof(drives));
    sectorCount[0] = lbaLow[0] = lbaMid[0] = lbaHigh[0] = 0;
    sectorCount[1] = lbaLow[1] = lbaMid[1] = lbaHigh[1] = 0;
    feature = device = error = 0;
    status                   = STATUS_READY;
    busyReads                = 0;
    hangingDrive             = NULL;
    dataSize = dataPosition = 0;
    busMasterCommand = busMasterStatus = control = 0;
    busMasterTable                               = 0;
    isUDMAWaiting = isAfterReset[0] = isAfterReset[1] = false;

    for (int i = 0; i < 2; i++) {
        uint16_t* identify = drives[i].identify;

        drives[i].exists   = true;
        for (int j = 0; j < 10; j++) {
            identify[10 + j] = word(i ? "DVD-SERIAL          " : "HDD-SERIAL          ", j);
        }
        for (int j = 0; j < 20; j++) {
            identify[27 + j] = word(i ? "FAKE DVD                                " : "FAKE HARD DRIVE                         ", j);
        }
        for (int j = 0; j < 4; j++) {
            identify[23 + j] = word("1.23    ", j);
        }
        identify[49] = 0x0600; // LBA and IORDY
    }

    uint16_t* identify       = drives[0].identify;
    identify[1]              = 16383; // Cylinders, heads and sectors
    identify[3]              = 16;
    identify[6]              = 63;
    identify[47]             = 0x8010; // 16 sectors per block
    identify[59]             = 0x0000;
    identify[60]             = 0xFFFF; // The most that 28 bits can address
    identify[61]             = 0x0FFF;
    identify[67]             = 120;
    identify[68]             = 120;
    identify[82]             = 0x0001; // SMART
    identify[84]             = 0x0003;
    identify[85]             = 0x0001;
    identify[86]             = 1 << 10; // 48 bits
    identify[88]             = 0x003F;
    identify[92]             = 0xFFFE;
    identify[93]             = 0x6000; // 80 conductors
    identify[100]            = 0x0000; // 1TB
    identify[101]            = 0x7470;
    identify[128]            = 0x0001;

    drives[1].isAtapi        = true;
    drives[1].needsAttention = true;
}

uint8_t* getFakeSector(FakeDrive* drive, uint64_t number) {
    for (int i = 0; i < drive->sectorCount && i < FAKE_SECTORS; i++) {
        if (drive->sectorNumbers[i] == number) {
            return drive->sectors[i];
        }
    }
    const int i = drive->sectorCount++ % FAKE_SECTORS;
    memset(drive->sectors[i], 0, sizeof(drive->sectors[i]));
    drive->sectorNumbers[i] = number;
    return drive->sectors[i];
}

// To data
static void readSectors(FakeDrive* drive, uint32_t count) {
    if (drive->isOnDisk) {
        CHECK(hostReadDisk(drive->lastSector * 512, data, count * 512));
        return;
    }
    for (uint32_t i = 0; i < count; i++) {
        memcpy(&data[i * 512], getFakeSector(drive, drive->lastSector + i), 512);
    }
}

// From data, the sectors from first to end - 1 of the command
static void writeSectors(FakeDrive* drive, uint32_t first, uint32_t end) {
    if (drive->isOnDisk) {
        CHECK(hostWriteDisk((drive->lastSector + first) * 512, &data[first * 512], (end - first) * 512));
        return;
    }
    for (uint32_t i = first; i < end; i++) {
        memcpy(getFakeSector(drive, drive->lastSector + i), &data[i * 512], 512);
    }
}

static void fail(void) {
    status   = STATUS_READY | STATUS_ERROR;
    error    = ERROR_ABORTED;
    dataSize = dataPosition = 0;
}

static void startData(uint32_t size, uint32_t block, bool receive) {
    dataSize     = size;
    dataPosition = 0;
    blockSize    = block;
    isReceiving  = receive;
    status       = STATUS_READY | STATUS_DATA;
}

static void sendIdentify(const FakeDrive* drive) {
    memcpy(data, drive->identify, 512);
    startData(512, 512, false);
}

static void startSectors(FakeDrive* drive, bool is48bits, bool isWrite, uint32_t block) {
    uint32_t count = sectorCount[0];

    if (is48bits) {
        count |= sectorCount[1] << 8;
        drive->lastSector = lbaLow[0] | (lbaMid[0] << 8) | (lbaHigh[0] << 16) | ((uint64_t)lbaLow[1] << 24) | ((uint64_t)lbaMid[1] << 32) | ((uint64_t)lbaHigh[1] << 40);
        count             = count ? count : 65536;
    } else if (device & 0x40) {
        drive->lastSector = lbaLow[0] | (lbaMid[0] << 8) | (lbaHigh[0] << 16) | ((device & 0x0F) << 24);
        count             = count ? count : 256;
    } else {
        drive->lastSector = ((lbaMid[0] | (lbaHigh[0] << 8)) * drive->identify[3] + (device & 0x0F)) * drive->identify[6] + lbaLow[0] - 1;
        count             = count ? count : 256;
    }
    drive->lastCount = count;
    // Without 48 bits a drive has up to 0x0FFFFFFF sectors, so the last one is 0x0FFFFFFE. Real ones refuse the next one.
    if (count > sizeof(data) / 512 || (is48bits == false && drive->lastSector + count > 0x0FFFFFFF)) {
        fail();
        return;
    }
    if (!isWrite && drive->failingReads > 0) {
        drive->failingReads--;
        fail();
        busyReads = 0;
        return;
    }
    if (!isWrite) {
        readSectors(drive, count);
    }
    startData(count * 512, block * 512, isWrite);
}

// Everything at once. The controller only stops being active if the table has as much as the drive sends or wants.
uint8_t     udmaTimings[2];

static bool isUDMAModeSet(const FakeDrive* drive) {
    static const uint8_t timings[] = {0xC2, 0xC1, 0xC0, 0xC4, 0xC5, 0xC6};

    return (drive->udmaMode & 0x40) && (drive->udmaMode & 7) < sizeof(timings) && udmaTimings[drive - drives] == timings[drive->udmaMode & 7];
}

static void runUDMA(FakeDrive* drive) {
    uint32_t  position = 0, end = dataSize;
    const int udmaError = drive->udmaError;

    drive->udmaCount++;
    if (drive->udmaFailures > 0 && --drive->udmaFailures == 0) {
        drive->udmaError = 0; // The next one works
    }

    CHECK((control & 0x02) && (busMasterCommand & 0x08) == (isReceiving ? 0 : 0x08) && busMasterTable % 4 == 0);
    if (isUDMAModeSet(drive) == false || udmaError == UDMA_STUCK) {
        return;
    }
    if (udmaError == UDMA_BUS_ERROR) {
        busMasterStatus = (busMasterStatus & ~0x01) | 0x02;
        return;
    }
    if (udmaError == UDMA_BAD_SECTOR) {
        end /= 2;
    }
    for (uint32_t i = 0; position < end; i++) {
        struct {
            uint32_t address;
            uint16_t size, flags;
        } entry;

        CHECK(busMasterTable / 0x10000 == (busMasterTable + i * 8 + 7) / 0x10000);
        memcpy(&entry, (const uint8_t*)busMasterTable + i * 8, 8);
        const uint32_t size = entry.size ? entry.size : 0x10000;
        CHECK(entry.address % 2 == 0 && size % 2 == 0 && entry.address / 0x10000 == (entry.address + size - 1) / 0x10000);
        const uint32_t part = size < end - position ? size : end - position;
        if (isReceiving) {
            memcpy(&data[position], (const uint8_t*)entry.address, part);
        } else {
            memcpy((uint8_t*)entry.address, &data[position], part);
        }
        position += part;
        if (entry.flags & 0x8000) {
            CHECK(position == end);
            if (position == dataSize && part == size) {
                busMasterStatus &= ~0x01;
            }
            break;
        }
    }
    if (isReceiving && udmaError != UDMA_BAD_CHECKSUM) {
        writeSectors(drive, 0, position / 512);
    }
    isUDMAWaiting = false;
    busyReads     = 2;
    status        = STATUS_READY;
    if (udmaError != 0) {
        fail();
        error = udmaError == UDMA_BAD_SECTOR ? 0x40 : 0x84;
    }
    dataSize = 0;
}

static void resetByController(void) {
    for (int i = 0; i < 2; i++) {
        drives[i].resetCount++;
        drives[i].identify[59] = 0; // Forgets the sectors per block
        isAfterReset[i]        = true;
        if (drives[i].isDeadAfterReset) {
            hangingDrive = &drives[i];
        }
        drives[i].needsAttention = drives[i].isAtapi;
    }
    device        = 0;
    status        = STATUS_READY;
    busyReads     = 3;
    isUDMAWaiting = false;
    dataSize = dataPosition = 0;
}

static void setSmartData(void) {
    uint8_t sum = 0;

    for (int i = 0; i < 511; i++) {
        data[i] = i * 7 + feature;
        sum += data[i];
    }
    data[511] = -sum;
}

// Sends count sectors of the fake service area, for the WD vendor reads
static void serveServiceArea(FakeDrive* drive, uint32_t count) {
    uint32_t len = count * 512;

    if (len > sizeof(drive->serviceArea)) {
        len = sizeof(drive->serviceArea);
    }
    memcpy(data, drive->serviceArea, len);
    startData(len, len, false);
}

// A whole Seagate terminal command was typed (its Return arrived): prepare the answer. Only the
// commands that print the password dump answer with anything; the rest just get an empty line.
static void sgFinishCommand(FakeDrive* drive) {
    drive->sgResponsePos = 0;
    if (drive->sgCommandLen == 4 && (memcmp(drive->sgCommand, "B570", 4) == 0 || memcmp(drive->sgCommand, "B0,0", 4) == 0)) {
        memcpy(drive->sgResponse, drive->serviceArea, drive->serviceAreaLen);
        drive->sgResponseLen = drive->serviceAreaLen;
    } else {
        drive->sgResponseLen = 0;
    }
    drive->sgCommandLen = 0;
}

static void runCommand(FakeDrive* drive) {
    const uint8_t multiple = drive->identify[59] & 0xFF;

    drive->lastCommand     = command;
    drive->isHoldingCable  = false;
    if (command == 0xA0 || command == 0xA1) {
        isAfterReset[drive - drives] = false;
    }
    status    = STATUS_READY;
    error     = 0;
    busyReads = 2;
    dataSize = dataPosition = 0;

    if (drive->hangingCommand && command == drive->hangingCommand) {
        hangingDrive = drive;
        return;
    }
    if (command == drive->refusedCommand) {
        fail();
        return;
    }
    if (drive->failingCommands > 0) {
        drive->failingCommands--;
        fail();
        return;
    }
    if (drive->isAtapi && command != 0xA0 && command != 0xA1 && command != 0xEF) {
        fail();
        lbaMid[0]  = 0x14;
        lbaHigh[0] = 0xEB;
        return;
    }

    switch (command) {
    case 0xEC:
        if (drive == &drives[0] && drives[1].isHoldingCable) {
            const uint16_t cable = drive->identify[93];

            drive->identify[93]  = cable == 0x6000 ? 0x4000 : cable;
            sendIdentify(drive);
            drive->identify[93] = cable;
        } else {
            sendIdentify(drive);
        }
        break;
    case 0xA1:
        if (drive->isAtapi) {
            sendIdentify(drive);
        } else {
            fail();
        }
        break;
    case 0xA0:
        if (feature & 1) { // DMA, the driver can't do that
            fail();
        } else {
            startData(12, 12, true);
        }
        break;
    case 0x20:
    case 0x24:
        startSectors(drive, command == 0x24, false, 1);
        break;
    case 0xC8:
    case 0x25:
        startSectors(drive, command == 0x25, false, 1);
        isUDMAWaiting = dataSize > 0;
        break;
    case 0xCA:
    case 0x35:
        startSectors(drive, command == 0x35, true, 1);
        isUDMAWaiting = dataSize > 0;
        break;
    case 0x30:
    case 0x34:
        startSectors(drive, command == 0x34, true, 1);
        break;
    case 0xC5:
    case 0x39:
        if (multiple == 0 || (drive->identify[59] & 0x100) == 0) {
            fail();
        } else {
            startSectors(drive, command == 0x39, true, multiple);
        }
        break;
    case 0xC6:
        if (sectorCount[0] > (drive->identify[47] & 0xFF)) {
            fail();
        } else {
            drive->identify[59] = 0x100 | sectorCount[0];
        }
        break;
    case 0xE0:
        drive->standbyCount++;
        break;
    case 0xE7:
    case 0xEA:
        drive->flushCount++;
        break;
    case 0xEF:
        if (feature == 3) {
            drive->transferMode = sectorCount[0];
            if (sectorCount[0] & 0x40) {
                drive->udmaMode     = sectorCount[0];
                drive->identify[88] = (drive->identify[88] & 0xFF) | (0x100 << (sectorCount[0] & 7));
            }
        }
        break;
    case 0xF1:
    case 0xF2:
    case 0xF6:
        startData(512, 512, true);
        break;
    case 0xB0:
        if (feature == 0xD6) { // WD ROYL seek module: it receives a 512 byte buffer
            startData(512, 512, true);
        } else if (feature == 0xD5) { // WD ROYL read module
            if (drive->wdVscMode) {
                serveServiceArea(drive, sectorCount[0] ? sectorCount[0] : 1);
            } else {
                fail();
            }
        } else if (lbaMid[0] != 0x4F || lbaHigh[0] != 0xC2) {
            fail();
        } else if (feature == 0xD0 || feature == 0xD1) {
            setSmartData();
            startData(512, 512, false);
        } else if (feature == 0xD8 || feature == 0xD9) {
            drive->identify[85] = feature == 0xD8;
        } else if (feature == 0xDA && drive->isFailing) {
            lbaMid[0]  = 0xF4;
            lbaHigh[0] = 0x2C;
        }
        break;
    case 0x8A: // WD enter service mode (module 42)
        if (feature == 0x57 && sectorCount[0] == 0x44 && lbaLow[0] == 0x43) {
            drive->wdServiceMode = true;
        } else {
            fail();
        }
        break;
    case 0x21: // WD read a module in service mode
        if (drive->wdServiceMode) {
            serveServiceArea(drive, sectorCount[0] ? sectorCount[0] : 1);
        } else {
            fail();
        }
        break;
    case 0x80: // WD ROYL enable (feature 0x45) or disable (0x44) vendor commands
        if (feature == 0x45) {
            drive->wdVscMode = true;
        } else if (feature == 0x44) {
            drive->wdVscMode = false;
        } else {
            fail();
        }
        break;
    case 0xFE: // Seagate diagnostic terminal: enter it, or type one byte
        if (sectorCount[0] == 0x44 && lbaLow[0] == 0x69 && lbaMid[0] == 0x61 && lbaHigh[0] == 0x47) {
            drive->sgState       = 1;
            drive->sgCommandLen  = 0;
            drive->sgResponseLen = drive->sgResponsePos = 0;
        } else if (drive->sgState) {
            const uint8_t typed = lbaHigh[0];

            if (typed == '\r') {
                sgFinishCommand(drive);
            } else if (drive->sgCommandLen < sizeof(drive->sgCommand) - 1) {
                drive->sgCommand[drive->sgCommandLen++] = typed;
            }
        }
        break;
    case 0xFF: // Seagate diagnostic terminal: read one byte of the answer
        if (drive->sgState && drive->sgResponsePos < drive->sgResponseLen) {
            lbaMid[0] = drive->sgResponse[drive->sgResponsePos++];
            sectorCount[0] &= ~1; // A byte is ready
        } else {
            sectorCount[0] |= 1; // Nothing more to send
        }
        break;
    default:
        fail();
        break;
    }
}

static void runPacket(FakeDrive* drive) {
    if (data[0] == 0x03) { // REQUEST SENSE
        memset(data, 0, 18);
        data[2]               = drive->needsAttention ? 6 : 0;
        drive->needsAttention = drive->isAlwaysAsking;
        startData(18, 18, false);
    } else if (drive->needsAttention) {
        fail();
        error = 0x60;
        return;
    } else if (data[0] == 0x28) { // READ
        drive->lastSector = ((uint32_t)data[2] << 24) | (data[3] << 16) | (data[4] << 8) | data[5];
        if (drive->failingReads > 0) {
            drive->failingReads--;
            fail();
            return;
        }
        memcpy(data, getFakeSector(drive, drive->lastSector), 2048);
        startData(2048, 2048, false);
    } else {
        fail();
        return;
    }
    lbaMid[0]  = dataSize & 0xFF;
    lbaHigh[0] = dataSize >> 8;
}

static void runSecurity(FakeDrive* drive) {
    uint16_t*      state   = &drive->identify[128];
    const bool     master  = data[0] & 1;
    uint8_t* const current = master ? drive->masterPassword : drive->password;

    if (command == 0xF1) { // Set password
        memcpy(current, &data[2], 32);
        if (master) {
            memcpy(&drive->identify[92], &data[34], 2);
        } else {
            *state |= 0x0002;
        }
    } else if ((*state & 0x0010) != 0 || memcmp(current, &data[2], 32) != 0) {
        if (++drive->wrongPasswords == 5) {
            *state |= 0x0010;
        }
        fail();
    } else {
        *state &= command == 0xF2 ? ~0x0004 : ~0x0006;
    }
}

// Everything, or a block, was received
static void receiveData(FakeDrive* drive) {
    const bool isEnd = dataPosition == dataSize;

    busyReads        = 2;
    if (command == 0xA0) {
        status   = STATUS_READY;
        dataSize = dataPosition = 0;
        runPacket(drive);
        return;
    }
    if (command >= 0xF0) {
        status = STATUS_READY;
        runSecurity(drive);
        return;
    }
    if (command == 0xB0) { // WD ROYL seek: the buffer it receives is ignored here
        status   = STATUS_READY;
        dataSize = dataPosition = 0;
        return;
    }

    if (drive->failingWrites > 0) {
        drive->failingWrites--;
        fail();
        return;
    }
    drive->blocksWritten++;
    writeSectors(drive, (dataPosition - 1) / blockSize * blockSize / 512, dataPosition / 512);
    if (isEnd) {
        status = STATUS_READY;
    }
}

static FakeDrive* getSelected(void) {
    return &drives[(device >> 4) & 1];
}

uint8_t fakeInputByte(uint16_t port) {
    if (!getSelected()->exists) {
        return 0;
    }
    switch (port) {
    case 0x1F1:
        return error;
    case 0x1F2:
        return sectorCount[0];
    case 0x1F3:
        return lbaLow[0];
    case 0x1F4:
        return lbaMid[0];
    case 0x1F5:
        return lbaHigh[0];
    case 0x1F6:
        return device;
    case 0x1F7:
    case 0x3F6:
        if (hangingDrive == getSelected()) {
            return STATUS_BUSY;
        }
        if (busyReads > 0) {
            busyReads--;
            return STATUS_BUSY;
        }
        if (getSelected()->isAtapi && isAfterReset[1]) {
            return 0;
        }
        return status;
    case 0xFF62:
        return busMasterStatus;
    default:
        CHECK(false); // Not a register that can be read
        return 0xFF;
    }
}

uint16_t fakeInputWord(uint16_t port) {
    uint16_t value;

    CHECK(port == 0x1F0);
    CHECK(isUDMAWaiting == false);
    if (dataSize == 0 || isReceiving || busyReads > 0) {
        return 0xFFFF;
    }
    memcpy(&value, &data[dataPosition], 2);
    dataPosition += 2;
    if (dataPosition == dataSize) {
        dataSize = dataPosition = 0;
        status                  = STATUS_READY;
    }
    return value;
}

static void setTwice(uint8_t* values, uint8_t value) {
    values[1] = values[0];
    values[0] = value;
}

void fakeOutputByte(uint16_t port, uint8_t value) {
    switch (port) {
    case 0x1F1:
        feature = value;
        break;
    case 0x1F2:
        setTwice(sectorCount, value);
        break;
    case 0x1F3:
        setTwice(lbaLow, value);
        break;
    case 0x1F4:
        setTwice(lbaMid, value);
        break;
    case 0x1F5:
        setTwice(lbaHigh, value);
        break;
    case 0x1F6:
        device = value;
        break;
    case 0x1F7:
        if (getSelected()->exists) {
            CHECK(busyReads == 0 && hangingDrive != getSelected()); // It isn't ready for a command
            CHECK(isUDMAWaiting == false && (busMasterCommand & 1) == 0);
            command = value;
            runCommand(getSelected());
        }
        break;
    case 0x3F6:
        if ((control & 0x04) && (value & 0x04) == 0) {
            resetByController();
        }
        control = value;
        break;
    case 0xFF60:
        if ((value & 1) && (busMasterCommand & 1) == 0) {
            CHECK((busMasterStatus & 0x02) == 0 && busMasterTable != 0);
            busMasterCommand = value;
            busMasterStatus |= 0x01;
            if (isUDMAWaiting) {
                runUDMA(getSelected());
            }
        } else if ((value & 1) == 0) {
            busMasterStatus &= ~0x01;
        }
        busMasterCommand = value;
        break;
    case 0xFF62: // 1 clears the error
        busMasterStatus = (busMasterStatus & 0x01) | (value & 0x60) | (busMasterStatus & ~value & 0x06);
        break;
    default:
        CHECK(false); // Not a register that can be written
        break;
    }
}

void fakeOutputWord(uint16_t port, uint16_t value) {
    CHECK(port == 0x1F0 && isUDMAWaiting == false);
    if (dataSize == 0 || !isReceiving || busyReads > 0) {
        return;
    }
    memcpy(&data[dataPosition], &value, 2);
    dataPosition += 2;
    if (dataPosition == dataSize || dataPosition % blockSize == 0) {
        receiveData(getSelected());
    }
}

void fakeOutputDword(uint16_t port, uint32_t value) {
    CHECK(port == 0xFF64);
    busMasterTable = value;
}
