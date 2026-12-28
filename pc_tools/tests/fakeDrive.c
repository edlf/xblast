// SPDX-License-Identifier: GPL-2.0-or-later

#include "fakeDrive.h"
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

static uint16_t         word(const char* text, int index) {
    return (text[index * 2] << 8) | text[index * 2 + 1];
}

void resetDrives(void) {
    memset(drives, 0, sizeof(drives));
    sectorCount[0] = lbaLow[0] = lbaMid[0] = lbaHigh[0] = 0;
    sectorCount[1] = lbaLow[1] = lbaMid[1] = lbaHigh[1] = 0;
    feature = device = error = 0;
    status                   = STATUS_READY;
    busyReads                = 0;
    hangingDrive             = NULL;
    dataSize = dataPosition = 0;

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
    if (count > sizeof(data) / 512) {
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
        for (uint32_t i = 0; i < count; i++) {
            memcpy(&data[i * 512], getFakeSector(drive, drive->lastSector + i), 512);
        }
    }
    startData(count * 512, block * 512, isWrite);
}

static void setSmartData(void) {
    uint8_t sum = 0;

    for (int i = 0; i < 511; i++) {
        data[i] = i * 7 + feature;
        sum += data[i];
    }
    data[511] = -sum;
}

static void runCommand(FakeDrive* drive) {
    const uint8_t multiple = drive->identify[59] & 0xFF;

    drive->lastCommand     = command;
    status                 = STATUS_READY;
    error                  = 0;
    busyReads              = 2;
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
        sendIdentify(drive);
        break;
    case 0xA1:
        if (drive->isAtapi) {
            sendIdentify(drive);
        } else {
            fail();
        }
        break;
    case 0xA0:
        startData(12, 12, true);
        break;
    case 0x20:
    case 0x24:
        startSectors(drive, command == 0x24, false, 1);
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
    case 0xE1:
        if (feature == 0x44 && lbaLow[0] == 0x4C && lbaMid[0] == 0x4E && lbaHigh[0] == 0x55 && (drive->identify[84] & 0x2000)) {
            drive->unloadCount++;
            lbaLow[0] = drive->isUnloadFailing ? 0x4C : 0xC4;
        }
        break;
    case 0xE7:
    case 0xEA:
        drive->flushCount++;
        break;
    case 0xEF:
        if (feature == 3) {
            drive->transferMode = sectorCount[0];
        }
        break;
    case 0xF1:
    case 0xF2:
    case 0xF6:
        startData(512, 512, true);
        break;
    case 0xB0:
        if (lbaMid[0] != 0x4F || lbaHigh[0] != 0xC2) {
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
    } else if (memcmp(current, &data[2], 32) != 0) {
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

    if (drive->failingWrites > 0) {
        drive->failingWrites--;
        fail();
        return;
    }
    drive->blocksWritten++;
    for (uint32_t i = (dataPosition - 1) / blockSize * blockSize / 512; i < dataPosition / 512; i++) {
        memcpy(getFakeSector(drive, drive->lastSector + i), &data[i * 512], 512);
    }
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
        return status;
    default:
        CHECK(false); // Not a register that can be read
        return 0xFF;
    }
}

uint16_t fakeInputWord(uint16_t port) {
    uint16_t value;

    CHECK(port == 0x1F0);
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
            command = value;
            runCommand(getSelected());
        }
        break;
    case 0x3F6:  // Control
    case 0xFF60: // Bus master
    case 0xFF62:
        break;
    default:
        CHECK(false); // Not a register that can be written
        break;
    }
}

void fakeOutputWord(uint16_t port, uint16_t value) {
    CHECK(port == 0x1F0);
    if (dataSize == 0 || !isReceiving || busyReads > 0) {
        return;
    }
    memcpy(&data[dataPosition], &value, 2);
    dataPosition += 2;
    if (dataPosition == dataSize || dataPosition % blockSize == 0) {
        receiveData(getSelected());
    }
}
