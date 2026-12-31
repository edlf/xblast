// SPDX-License-Identifier: GPL-2.0-or-later

// The other tests replace the whole driver. This has its own copy, that talks to the drives of fakeDrive.c
#define driveInfo ideInfo

#include "BootEEPROM.h"
#include "BootIde.h"
#include "fakeDrive.h"
#include "fakes.h"
#include "ioports.h"
#include "lib/misc/threads.h"
#include "lib/time/timeManagement.h"
#include "pci.h"
#include "string.h"
#include "tests.h"

static uint32_t pciTimings, ticks;
static void (*mainLoop)(void); // Runs during wait_ms(), can be NULL

static void setPciTimings(uint32_t value) {
    pciTimings = value;
}

static void setUDMATiming(uint32_t address, uint8_t value) {
    CHECK(address == 0x63 || address == 0x62);
    udmaTimings[0x63 - address] = value;
}

// Only the timer is read this way. Every read takes 1 ms.
static uint32_t inputTicks(uint16_t port) {
    CHECK(port == TIMER_PORT);
    return ticks += TIMER_TICKS_PER_MS;
}

static void waitWithMainLoop(void) {
    if (mainLoop != NULL) {
        mainLoop();
    }
}

#define IoInputByte                            fakeInputByte
#define IoInputWord                            fakeInputWord
#define IoInputDword                           inputTicks
#define IoOutputByte                           fakeOutputByte
#define IoOutputWord                           fakeOutputWord
#define IoOutputDword                          fakeOutputDword
#define PciWriteDword(bus, device, reg, value) setPciTimings(value)
#define PciWriteByte(bus, device, reg, value)  setUDMATiming(reg, value)
#define wait_ms(ms)                            waitWithMainLoop()
#define wait_us_blocking(us)
#define BootIdeReadSector       ideReadSector
#define BootIdeReadSectorPIO    ideReadSectorPIO
#define BootIdeSetUDMAMode      ideSetUDMAMode
#define BootIdeReadUDMA         ideReadUDMA
#define BootIdeWriteUDMA        ideWriteUDMA
#define BootIdeReadMultiple     ideReadMultiple
#define BootIdeWriteSector      ideWriteSector
#define BootIdeWriteMultiple    ideWriteMultiple
#define BootIdeWriteMultiplePIO ideWritePIO
#define BootIdeFlushCache       ideFlushCache
#define BootIdeStandby          ideStandby
#define BootIdeCanVendorUnlock  ideCanVendorUnlock
#define BootIdeVendorUnlock     ideVendorUnlock

// Used in BootIde.c before they're defined there
bool ideCalculatePassword(const int driveId, uint8_t* password, const EEPROMDATA* source);
int  ideSendPassword(const int driveId, const ide_command_t command, const void* password, const bool isMaster);
#define CalculateDrivePassword ideCalculatePassword
#define BootIdeSetPassword     ideSetPassword
#define BootIdeSendPassword    ideSendPassword
#include "drivers/ide/BootIde.c"

static uint8_t written[256 * 512], readBack[2048];

static void    start(void) {
    resetXbox(NO_MODCHIP, false);
    resetDrives();
    for (int i = 0; i < sizeof(written); i++) {
        written[i] = i * 7 + i / 512;
    }
}

static void testDetection(void) {
    startTest("IDE: detection of the drives");
    start();
    BootIdeInit();
    CHECK(ideInfo[0].exists && ideInfo[0].isAtapi == false);
    CHECK(strcmp((char*)ideInfo[0].model, "FAKE HARD DRIVE") == 0);
    CHECK(strcmp((char*)ideInfo[0].serial, "HDD-SERIAL") == 0);
    CHECK(ideInfo[0].modelLength == 15 && ideInfo[0].serialLength == 10);
    CHECK(ideInfo[0].sectorCount == 0x74700000);
    CHECK(ideInfo[0].hasLBA);
    CHECK(ideInfo[0].sectorsPerBlock == 16);
    CHECK(ideInfo[0].cableConductors == 80 && ideInfo[1].cableConductors == 80);
    CHECK(ideInfo[0].hasSMART && ideInfo[0].isSMARTEnabled);
    CHECK(drives[0].transferMode == 0x09 && pciTimings == 0x65656565);
    CHECK(ideInfo[1].exists && ideInfo[1].isAtapi);
    CHECK(drives[1].needsAttention == false);

    start();
    drives[0].identify[67] = 600;
    drives[1].exists       = false;
    BootIdeInit();
    CHECK(drives[0].transferMode == 0x08 && pciTimings == 0xA8A8A8A8);
    CHECK(ideInfo[0].exists && ideInfo[1].exists == false);
    CHECK(ideReadSectorPIO(0, readBack, 5, 0, 512) == 0); // The master is selected again
    CHECK(ideReadSectorPIO(1, readBack, 5, 0, 512) == 4);
    CHECK(ideReadSectorPIO(2, readBack, 5, 0, 512) == 1);
}

// XBlast has to start anyway, with the hard drive
static void testBrokenDVDDrive(void) {
    static const uint8_t hanging[] = {IDE_CMD_IDENTIFY, IDE_CMD_PACKET_IDENTIFY, IDE_CMD_ATAPI_PACKET};

    startTest("IDE: a DVD drive that doesn't answer");
    for (int i = 0; i < sizeof(hanging); i++) {
        start();
        drives[1].hangingCommand  = hanging[i];
        const uint32_t startTicks = ticks;
        BootIdeInit();
        CHECK((ticks - startTicks) / TIMER_TICKS_PER_MS >= 30000 && (ticks - startTicks) / TIMER_TICKS_PER_MS < 33000);
        CHECK(ideInfo[0].exists && ideReadSectorPIO(0, readBack, 5, 0, 512) == 0);
        CHECK(ideInfo[1].exists == (hanging[i] == IDE_CMD_ATAPI_PACKET));
    }

    start();
    drives[1].isAlwaysAsking  = true;
    const uint32_t startTicks = ticks;
    BootIdeInit();
    CHECK((ticks - startTicks) / TIMER_TICKS_PER_MS < 1000);
    CHECK(ideInfo[1].exists && ideReadSectorPIO(0, readBack, 5, 0, 512) == 0);

    // Without one it doesn't wait at all
    start();
    drives[1].exists            = false;
    const uint32_t withoutDrive = ticks;
    BootIdeInit();
    CHECK((ticks - withoutDrive) / TIMER_TICKS_PER_MS < 1000);
}

static void testSectors(void) {
    static const uint64_t sectors[] = {0, 1, 0x123456, 0x0FFFFFFE, 0x0FFFFFFF, 0x10000000, 0x74600000, 0x123456789ABCull};
    static const uint8_t  counts[]  = {1, 15, 16, 17, 48};

    startTest("IDE: read and write sectors");
    start();
    BootIdeInit();
    for (int i = 0; i < sizeof(sectors) / sizeof(sectors[0]); i++) {
        CHECK(writeSectorPIO(0, &written[i * 512], sectors[i], 1) == 0);
        CHECK(drives[0].lastSector == sectors[i] && drives[0].lastCount == 1);
        CHECK(drives[0].lastCommand == (sectors[i] >= 0x0FFFFFFF ? IDE_CMD_WRITE_EXT : IDE_CMD_WRITE));
        CHECK(ideReadSectorPIO(0, readBack, sectors[i], 0, 512) == 0);
        CHECK(memcmp(readBack, &written[i * 512], 512) == 0);
        CHECK(ideReadSectorPIO(0, readBack, sectors[i], 100, 50) == 0);
        CHECK(memcmp(readBack, &written[i * 512 + 100], 50) == 0);

        for (int j = 0; j < sizeof(counts); j++) {
            CHECK(ideWritePIO(0, written, sectors[i], counts[j], 1) == 0);
            CHECK(drives[0].lastSector == sectors[i] && drives[0].lastCount == counts[j]);
            for (int k = 0; k < counts[j]; k++) {
                CHECK(memcmp(getFakeSector(&drives[0], sectors[i] + k), &written[k * 512], 512) == 0);
            }
        }
    }

    // The most that fits in a command, with 28 and 48 bits. 0 is the same as 256.
    CHECK(ideWritePIO(0, written, 1000, 256, 1) == 0 && drives[0].lastCount == 256);
    CHECK(ideWritePIO(0, written, 0x20000000, 256, 1) == 0 && drives[0].lastCount == 256);
    CHECK(ideWritePIO(0, written, 0x0FFFFF80, 0, 1) == 0 && drives[0].lastCount == 256);
    CHECK(drives[0].lastCommand == IDE_CMD_WRITE_MULTIPLE_EXT);

    CHECK(ideFlushCache(0) == 0 && drives[0].flushCount == 1);

    // The biggest drive without 48 bits, up to its last sector
    start();
    drives[0].identify[86] = 0;
    BootIdeInit();
    CHECK(ideInfo[0].sectorCount == 0x0FFFFFFF);
    CHECK(ideWritePIO(0, written, 0x0FFFFFFF - 16, 16, 1) == 0 && drives[0].lastCommand == IDE_CMD_WRITE_MULTIPLE);
    CHECK(ideReadSectorPIO(0, readBack, 0x0FFFFFFE, 0, 512) == 0 && memcmp(readBack, &written[15 * 512], 512) == 0);
    CHECK(drives[0].lastCommand == IDE_CMD_READ);
    CHECK(ideFlushCache(0) == 0 && drives[0].lastCommand == IDE_CMD_CACHE_FLUSH);

    // Old drives: no LBA, and a sector at a time
    start();
    drives[0].identify[47] = 0;
    drives[0].identify[49] = 0;
    BootIdeInit();
    CHECK(ideInfo[0].hasLBA == false);
    CHECK(ideWritePIO(0, written, 123456, 5, 1) == 0);
    CHECK(drives[0].lastSector == 123460 && drives[0].lastCommand == IDE_CMD_WRITE);
    CHECK(ideReadSectorPIO(0, readBack, 123458, 0, 512) == 0 && memcmp(readBack, &written[2 * 512], 512) == 0);
}

static void testStandby(void) {
    static const uint8_t hanging[] = {IDE_CMD_CACHE_FLUSH_EXT, IDE_CMD_STANDBY_IMMEDIATE};

    startTest("IDE: standby before the power is cut");
    start();
    BootIdeInit();
    drives[1].lastCommand = 0;
    ideStandby();
    CHECK(drives[0].flushCount == 1 && drives[0].standbyCount == 1);
    CHECK(drives[0].lastCommand == IDE_CMD_STANDBY_IMMEDIATE); // After the flush
    CHECK(drives[1].lastCommand == 0);                         // Nothing for the DVD drive

    // Still stops if it can't flush
    start();
    BootIdeInit();
    drives[0].refusedCommand = IDE_CMD_CACHE_FLUSH_EXT;
    ideStandby();
    CHECK(drives[0].flushCount == 0 && drives[0].standbyCount == 1);

    // No drives
    start();
    drives[0].exists = drives[1].exists = false;
    BootIdeInit();
    ideStandby();
    CHECK(drives[0].standbyCount == 0 && drives[1].standbyCount == 0);

    // A drive that never answers can't prevent the power off. The timer starts again from 0 meanwhile.
    for (int i = 0; i < sizeof(hanging); i++) {
        start();
        BootIdeInit();
        drives[0].hangingCommand  = hanging[i];
        ticks                     = 0xFFFFFFFF - TIMER_TICKS_PER_MS * 5000;
        const uint32_t startTicks = ticks;
        ideStandby();
        CHECK(drives[0].lastCommand == hanging[i]);
        CHECK((ticks - startTicks) / TIMER_TICKS_PER_MS >= 9900 && (ticks - startTicks) / TIMER_TICKS_PER_MS < 11000);
    }
}

static void testErrors(void) {
    startTest("IDE: errors");
    start();
    BootIdeInit();

    drives[0].blocksWritten = 0;
    drives[0].failingWrites = 1;
    CHECK(ideWritePIO(0, written, 100, 64, 1) != 0);
    CHECK(drives[0].blocksWritten == 0); // Nothing more was sent
    drives[0].failingWrites = 2;
    CHECK(ideWritePIO(0, written, 100, 64, 3) == 0);
    CHECK(drives[0].blocksWritten == 4);
    drives[0].failingWrites = 1;
    CHECK(writeSectorPIO(0, written, 100, 1) != 0);
    drives[0].failingWrites = 1;
    CHECK(writeSectorPIO(0, written, 100, 2) == 0);
    drives[0].failingCommands = 1;
    CHECK(writeSectorPIO(0, written, 100, 2) != 0);

    // A drive that refuses SET MULTIPLE is still used with LBA, other sectors would be written without it
    start();
    drives[0].refusedCommand = IDE_CMD_SET_MULTIPLE_MODE;
    BootIdeInit();
    CHECK(ideInfo[0].exists);
    CHECK(writeSectorPIO(0, written, 0x0ABCDEF0, 1) == 0 && drives[0].lastSector == 0x0ABCDEF0);
    CHECK(ideWritePIO(0, written, 1000, 5, 1) == 0 && drives[0].lastSector == 1004); // One by one
    CHECK(drives[0].transferMode == 0x09 && ideInfo[0].hasSMART);                    // The rest was done too
}

static void testPasswords(void) {
    uint8_t password[32] = {0};

    startTest("IDE: passwords");
    start();
    BootIdeInit();
    CHECK(CalculateDrivePassword(0, password, &eeprom));
    CHECK(BootIdeSetPassword(0, password) == 0);
    CHECK(hasDrivePassword(0));
    CHECK(memcmp(drives[0].password, password, 32) == 0);
    CHECK(memcmp(drives[0].masterPassword, "TEAMASSEMBLY\0", 13) == 0);

    // An error before doesn't matter
    drives[0].failingCommands = 1;
    CHECK(ideReadSectorPIO(0, readBack, 5, 0, 512) != 0);
    CHECK(BootIdeSetPassword(0, password) == 0);

    // After a power off
    drives[0].identify[128] |= 0x0004;
    BootIdeInit();
    CHECK(isDriveLocked(0) == false);

    CHECK(BootIdeSendPassword(0, IDE_CMD_SECURITY_DISABLE, "WRONG", true) != 0);
    CHECK(hasDrivePassword(0));
    CHECK(BootIdeSendPassword(0, IDE_CMD_SECURITY_DISABLE, "TEAMASSEMBLY", true) == 0);
    CHECK(hasDrivePassword(0) == false);

    // Locked with another EEPROM
    drives[0].identify[128] |= 0x0006;
    drives[0].password[0] ^= 1;
    BootIdeInit();
    CHECK(ideInfo[0].exists && isDriveLocked(0));

    // Starting took one attempt, and each drive allows 5
    drives[0].wrongPasswords = 1;
    for (int i = 0; i < 4; i++) {
        CHECK(isDriveLockedOut(0) == false);
        CHECK(BootIdeSendPassword(0, IDE_CMD_SECURITY_UNLOCK, "WRONG", true) != 0);
    }
    CHECK(isDriveLockedOut(0) && isDriveLocked(0));
}

static void testSMART(void) {
    startTest("IDE: S.M.A.R.T.");
    start();
    BootIdeInit();
    CHECK(driveGetSMARTStatus(0) == 0);
    drives[0].isFailing = true;
    CHECK(driveGetSMARTStatus(0) == 1);
    CHECK(driveSetSMART(0, false) && ideInfo[0].isSMARTEnabled == false);
    CHECK(driveSetSMART(0, true) && ideInfo[0].isSMARTEnabled);
    CHECK(driveSMARTReadData(0, SMART_READ_VALUES, readBack) && readBack[1] == 7 + 0xD0);
    drives[0].failingCommands = 1;
    CHECK(driveSMARTReadData(0, SMART_READ_THRESHOLDS, readBack) == false);
}

static void testDVD(void) {
    startTest("IDE: DVD drive");
    start();
    BootIdeInit();
    memcpy(getFakeSector(&drives[1], 0x12345), written, 2048);
    CHECK(ideReadSectorPIO(1, readBack, 0x12345, 0, 2048) == 0);
    CHECK(memcmp(readBack, written, 2048) == 0);
    CHECK(ideReadSectorPIO(1, readBack, 0x12345, 0, 512) != 0);

    // The registers still have what the other drive got
    CHECK(driveSMARTReadData(0, SMART_READ_THRESHOLDS, readBack));
    CHECK(ideReadSectorPIO(1, readBack, 0x12345, 0, 2048) == 0);

    drives[1].needsAttention = true; // Another disc
    CHECK(ideReadSectorPIO(1, readBack, 0x12345, 0, 2048) != 0);
    CHECK(ideReadSectorPIO(1, readBack, 0x12345, 0, 2048) == 0);
}

static uint8_t udmaData[2 * 0x10000 + 256 * 512 + 64] __attribute__((aligned(0x10000)));

static bool    canReadUDMA(uint32_t offset, uint64_t sector, uint32_t count) {
    memset(udmaData, 0xEE, sizeof(udmaData));
    if (ideReadUDMA(0, &udmaData[offset], sector, count) != 0 || drives[0].lastSector != sector || drives[0].lastCount != count) {
        return false;
    }
    for (uint32_t i = 0; i < sizeof(udmaData); i++) { // Nothing around it changes
        if ((i < offset || i >= offset + count * 512) && udmaData[i] != 0xEE) {
            return false;
        }
    }
    for (uint32_t i = 0; i < count && i < FAKE_SECTORS / 2; i++) {
        if (memcmp(&udmaData[offset + i * 512], &written[i * 512], 512) != 0) {
            return false;
        }
    }
    return true;
}

static void testUDMA(void) {
    static const uint64_t sectors[] = {0, 0x123456, 0x0FFFFFEF, 0x0FFFFFF0, 0x0FFFFFFE, 0x0FFFFFFF, 0x10000000, 0x74600000};
    static const uint32_t offsets[] = {0, 4, 0x8000, 0xFE00, 0xFFFC, 0x10000};
    static const uint8_t  counts[]  = {1, 16, 17, 32};

    startTest("IDE: UDMA reads");
    start();
    BootIdeInit();
    CHECK(drives[0].udmaMode == 0); // Not before it's used
    for (int i = 0; i < sizeof(sectors) / sizeof(sectors[0]); i++) {
        CHECK(ideWritePIO(0, written, sectors[i], 32, 1) == 0);
        for (int j = 0; j < sizeof(offsets) / sizeof(offsets[0]); j++) {
            for (int k = 0; k < sizeof(counts); k++) {
                CHECK(canReadUDMA(offsets[j], sectors[i], counts[k]));
                CHECK(drives[0].lastCommand == (sectors[i] + counts[k] > 0x0FFFFFFF ? IDE_CMD_READ_DMA_EXT : IDE_CMD_READ_DMA));
            }
        }
        // PIO still works
        CHECK(ideReadSectorPIO(0, readBack, sectors[i] + 1, 0, 512) == 0 && memcmp(readBack, &written[512], 512) == 0);
    }
    CHECK(drives[0].udmaMode == 0x42 && ideInfo[0].isUDMAEnabled && drives[0].resetCount == 0);

    // The most at once: up to 3 entries in the table
    for (int i = 0; i < sizeof(offsets) / sizeof(offsets[0]); i++) {
        CHECK(ideReadUDMA(0, &udmaData[offsets[i]], 5000, 256) == 0 && drives[0].lastCount == 256);
    }

    drives[0].lastCommand = 0;
    CHECK(ideReadUDMA(0, udmaData, 5000, 0) != 0 && ideReadUDMA(0, udmaData, 5000, 257) != 0);
    CHECK(ideReadUDMA(0, &udmaData[2], 5000, 1) != 0);
    CHECK(ideReadUDMA(1, udmaData, 5000, 1) != 0 && ideReadUDMA(2, udmaData, 5000, 1) != 0);
    CHECK(drives[0].lastCommand == 0);

    // Drives that can't
    start();
    drives[0].identify[88] = 0x0003;
    BootIdeInit();
    CHECK(ideReadUDMA(0, udmaData, 5000, 1) != 0 && drives[0].udmaMode == 0);
    start();
    BootIdeInit();
    drives[0].refusedCommand = IDE_CMD_SET_FEATURES;
    CHECK(ideReadUDMA(0, udmaData, 5000, 1) != 0 && drives[0].lastCommand == IDE_CMD_SET_FEATURES && contains(screen, "The drive refused UDMA2"));
    CHECK(ideReadSectorPIO(0, readBack, 5, 0, 512) == 0);
}

static void testUDMAErrors(void) {
    startTest("IDE: failed UDMA reads");
    for (int error = UDMA_BAD_SECTOR; error <= UDMA_BUS_ERROR; error++) {
        const bool isReset = error == UDMA_STUCK || error == UDMA_BUS_ERROR; // Not needed if the drive ended the command

        start();
        BootIdeInit();
        CHECK(ideWritePIO(0, written, 100, 32, 1) == 0 && canReadUDMA(0, 100, 32));
        memcpy(getFakeSector(&drives[1], 50), written, 2048);
        drives[0].udmaError       = error;
        const uint32_t startTicks = ticks;
        CHECK(ideReadUDMA(0, udmaData, 100, 32) != 0);
        CHECK((ticks - startTicks) / TIMER_TICKS_PER_MS < 21000);
        CHECK(contains(screen, "UDMA failed at sector 100."));
        CHECK(drives[0].resetCount == isReset && ideInfo[0].exists && ideInfo[1].exists);

        // Everything else works like before
        CHECK(ideInfo[0].sectorsPerBlock == 16 && drives[0].identify[59] == 0x110);
        CHECK(ideReadSectorPIO(0, readBack, 101, 0, 512) == 0 && memcmp(readBack, &written[512], 512) == 0);
        CHECK(ideWritePIO(0, written, 100, 32, 1) == 0 && drives[0].lastCommand == IDE_CMD_WRITE_MULTIPLE);
        CHECK(ideReadSectorPIO(1, readBack, 50, 0, 2048) == 0 && memcmp(readBack, written, 2048) == 0);
        drives[0].udmaError = 0;
        CHECK(canReadUDMA(0, 100, 32));
    }

    // Better no drive than one that mixes up the data
    start();
    BootIdeInit();
    drives[0].udmaError        = UDMA_STUCK;
    drives[0].isDeadAfterReset = true;
    CHECK(ideReadUDMA(0, udmaData, 100, 32) != 0);
    CHECK(ideInfo[0].exists == false && ideReadSectorPIO(0, readBack, 100, 0, 512) == 4);
    CHECK(contains(screen, "The master drive doesn't answer anymore"));
}

static bool canWriteUDMA(uint32_t offset, uint64_t sector, uint32_t count) {
    static const uint8_t zeros[2 * 512];

    CHECK(ideWritePIO(0, zeros, sector + count, 2, 1) == 0);
    memset(udmaData, 0xEE, sizeof(udmaData));
    memcpy(&udmaData[offset], written, count * 512);
    if (ideWriteUDMA(0, &udmaData[offset], sector, count) != 0 || drives[0].lastSector != sector || drives[0].lastCount != count) {
        return false;
    }
    for (uint32_t i = 0; i < count; i++) {
        if (memcmp(getFakeSector(&drives[0], sector + i), &written[i * 512], 512) != 0) {
            return false;
        }
    }
    return memcmp(getFakeSector(&drives[0], sector + count), zeros, 512) == 0; // The next one is still the same
}

static void testUDMAWrites(void) {
    static const uint64_t sectors[] = {1, 0x123456, 0x0FFFFFEF, 0x0FFFFFFF, 0x74600000};
    static const uint32_t offsets[] = {0, 4, 0xFE00, 0xFFFC};
    static const uint8_t  counts[]  = {1, 16, 17, 32};

    startTest("IDE: UDMA writes");
    for (int isSmall = 0; isSmall < 2; isSmall++) {
        start();
        if (isSmall) {
            drives[0].identify[86] = 0; // Without 48 bits
        }
        BootIdeInit();
        for (int i = 0; i < (isSmall ? 2 : 5); i++) {
            for (int j = 0; j < sizeof(offsets) / sizeof(offsets[0]); j++) {
                for (int k = 0; k < sizeof(counts); k++) {
                    CHECK(canWriteUDMA(offsets[j], sectors[i], counts[k]));
                    CHECK(drives[0].lastCommand == (isSmall ? IDE_CMD_WRITE_DMA : IDE_CMD_WRITE_DMA_EXT));
                }
            }
        }
        CHECK(drives[0].udmaMode == 0x42 && drives[0].resetCount == 0);
        CHECK(canWriteUDMA(0, 0x123456, 32) && canReadUDMA(0, 0x123456, 32)); // Both directions
    }
    drives[0].lastCommand = 0;
    CHECK(ideWriteUDMA(0, udmaData, 5000, 0) != 0 && ideWriteUDMA(0, udmaData, 5000, 257) != 0 && ideWriteUDMA(0, &udmaData[1], 5000, 1) != 0);
    CHECK(ideWriteUDMA(1, udmaData, 5000, 1) != 0 && ideWriteUDMA(2, udmaData, 5000, 1) != 0);
    CHECK(drives[0].lastCommand == 0);

    for (int error = UDMA_BAD_SECTOR; error <= UDMA_BUS_ERROR; error++) {
        start();
        BootIdeInit();
        drives[0].udmaError = error;
        CHECK(ideWriteUDMA(0, written, 100, 32) != 0 && contains(screen, "UDMA failed at sector 100."));
        CHECK(drives[0].resetCount == (error == UDMA_STUCK || error == UDMA_BUS_ERROR));
        CHECK(ideWritePIO(0, written, 100, 32, 1) == 0 && drives[0].lastCommand == IDE_CMD_WRITE_MULTIPLE); // PIO still works
        CHECK(memcmp(getFakeSector(&drives[0], 131), &written[31 * 512], 512) == 0);
        drives[0].udmaError = 0;
        CHECK(canWriteUDMA(0, 100, 32));
    }
}

static bool canReadMultiple(uint32_t offset, uint64_t sector, uint32_t count) {
    memset(udmaData, 0xEE, sizeof(udmaData));
    if (ideReadMultiple(0, &udmaData[offset], sector, count) != 0 || memcmp(&udmaData[offset], written, count * 512) != 0) {
        return false;
    }
    return (offset == 0 || udmaData[offset - 1] == 0xEE) && udmaData[offset + count * 512] == 0xEE;
}

static void testReadMultiple(void) {
    static const uint32_t offsets[] = {0, 1, 2, 3, 4, 0xFFFD};
    static const uint32_t counts[]  = {1, 31, 32, 33, 60};

    startTest("IDE: reads of many sectors, with UDMA if possible");
    start();
    BootIdeInit();
    CHECK(ideWritePIO(0, written, 0x0FFFFFE0, 60, 1) == 0);
    for (int i = 0; i < sizeof(offsets) / sizeof(offsets[0]); i++) {
        for (int j = 0; j < sizeof(counts) / sizeof(counts[0]); j++) {
            CHECK(canReadMultiple(offsets[i], 0x0FFFFFE0, counts[j]));
            CHECK(drives[0].lastCommand == IDE_CMD_READ_DMA || drives[0].lastCommand == IDE_CMD_READ_DMA_EXT);
        }
    }
    CHECK(ideReadMultiple(0, udmaData, 1000, 300) == 0 && drives[0].lastSector == 1256 && drives[0].lastCount == 44);
    CHECK(ideReadMultiple(0, udmaData, 1000, 0) == 0);
    CHECK(ideReadMultiple(2, udmaData, 1000, 1) != 0);
    CHECK(usesUDMA(0) && usesUDMA(1) == false);

    // PIO for the ones that can't
    for (int i = 0; i < 3; i++) {
        start();
        drives[0].identify[88] = i == 0 ? 0x0003 : 0x003F;
        drives[0].identify[49] = i == 1 ? 0 : 0x0600;
        BootIdeInit();
        CHECK(ideWritePIO(0, written, 100, 40, 1) == 0);
        drives[0].refusedCommand = i == 2 ? IDE_CMD_SET_FEATURES : 0;
        CHECK(canReadMultiple(0, 100, 40) && drives[0].lastCommand == IDE_CMD_READ && usesUDMA(0) == false);
    }
}

// One that fails three times isn't tried again. A bad sector is only tried once.
static int getExpectedTries(int error, int transfers) {
    if (error == UDMA_BAD_SECTOR) {
        return transfers < 3 ? transfers : 3;
    }
    if (error == UDMA_BAD_CHECKSUM) {
        return transfers < 3 ? transfers * 3 : 9;
    }
    return 3; // Stuck
}

static void testReadFallback(void) {
    startTest("IDE: back to PIO if UDMA doesn't work several times");
    for (int error = UDMA_BAD_SECTOR; error <= UDMA_BUS_ERROR; error++) {
        const bool isStuck = error == UDMA_STUCK || error == UDMA_BUS_ERROR;

        start();
        BootIdeInit();
        CHECK(ideWritePIO(0, written, 100, 40, 1) == 0);
        drives[0].udmaError = error;
        for (int i = 1; i <= 5; i++) {
            CHECK(canReadMultiple(i % 2, 100, 20)); // The data is always right
            CHECK(drives[0].lastCommand == IDE_CMD_READ && usesUDMA(0) == (isStuck == false && i < 3));
            CHECK(drives[0].udmaCount == getExpectedTries(error, i));
        }
        CHECK(drives[0].resetCount == (isStuck ? 3 : 0) && ideInfo[1].exists);
        CHECK(strcmp(screen, "") == 0); // Nothing to worry about
    }

    // The second or third try works, without PIO. That never turns UDMA off.
    for (int error = UDMA_BAD_CHECKSUM; error <= UDMA_BUS_ERROR; error++) {
        start();
        BootIdeInit();
        CHECK(ideWritePIO(0, written, 100, 40, 1) == 0);
        for (int i = 0; i < 10; i++) {
            drives[0].udmaError    = error;
            drives[0].udmaFailures = 1 + i % 2;
            CHECK(canReadMultiple(i % 2, 100, 20) && drives[0].lastCommand == IDE_CMD_READ_DMA);
            CHECK(usesUDMA(0) && ideInfo[0].udmaFailures == 0 && ideInfo[1].exists);
        }
    }

    // PIO now and then doesn't turn it off either
    start();
    BootIdeInit();
    CHECK(ideWritePIO(0, written, 100, 40, 1) == 0);
    for (int i = 0; i < 10; i++) {
        drives[0].udmaError    = UDMA_BAD_CHECKSUM;
        drives[0].udmaFailures = 3;
        CHECK(canReadMultiple(0, 100, 20) && drives[0].lastCommand == IDE_CMD_READ);
        CHECK(canReadMultiple(0, 100, 20) && drives[0].lastCommand == IDE_CMD_READ_DMA && usesUDMA(0));
    }

    // A bad sector isn't the fault of UDMA
    for (int i = 0; i < 5; i++) {
        clearScreen();
        drives[0].failingReads = 3 + 1; // UDMA, then PIO
        CHECK(ideReadMultiple(0, udmaData, 100, 20) != 0 && contains(screen, "Unable to read sector 100"));
    }
    CHECK(canReadMultiple(0, 100, 20) && usesUDMA(0) && drives[0].lastCommand == IDE_CMD_READ_DMA);

    // The drive is gone
    drives[0].udmaError        = UDMA_STUCK;
    drives[0].isDeadAfterReset = true;
    CHECK(ideReadMultiple(0, udmaData, 100, 20) == 4 && ideInfo[0].exists == false && drives[0].resetCount == 1);
}

static void testSingleSectors(void) {
    startTest("IDE: UDMA for single sectors too");
    start();
    BootIdeInit();
    CHECK(ideWriteSector(0, &written[1], 1000, 1) == 0 && drives[0].lastCommand == IDE_CMD_WRITE_DMA_EXT && drives[0].lastCount == 1);
    CHECK(ideReadSector(0, readBack, 1000, 0, 512) == 0 && drives[0].lastCommand == IDE_CMD_READ_DMA && memcmp(readBack, &written[1], 512) == 0);
    memset(readBack, 0xEE, sizeof(readBack));
    CHECK(ideReadSector(0, &readBack[1], 1000, 100, 50) == 0 && memcmp(&readBack[1], &written[101], 50) == 0);
    CHECK(readBack[0] == 0xEE && readBack[51] == 0xEE);

    // The DVD drive, and wrong ones
    memcpy(getFakeSector(&drives[1], 50), written, 2048);
    CHECK(ideReadSector(1, readBack, 50, 0, 2048) == 0 && memcmp(readBack, written, 2048) == 0 && drives[1].udmaCount == 0);
    CHECK(ideReadSector(2, readBack, 5, 0, 512) == 1 && ideWriteSector(2, readBack, 5, 1) == 1);

    // Back to PIO
    drives[0].udmaError = UDMA_BAD_CHECKSUM;
    for (int i = 1; i <= 4; i++) {
        CHECK(ideReadSector(0, readBack, 1000, 0, 512) == 0 && memcmp(readBack, &written[1], 512) == 0);
        CHECK(drives[0].lastCommand == IDE_CMD_READ && usesUDMA(0) == (i < 3));
    }

    // Not while the drives are detected
    isInitDone              = false;
    ideInfo[0].udmaFailures = 0;
    CHECK(ideReadSector(0, readBack, 1000, 0, 512) == 0 && drives[0].lastCommand == IDE_CMD_READ && drives[0].udmaCount == 3 + 9);
}

static void testUDMAModes(void) {
    static const uint8_t timings[] = {0xC2, 0xC1, 0xC0, 0xC4, 0xC5, 0xC6};

    startTest("IDE: other UDMA modes");
    start();
    BootIdeInit();
    for (int mode = 5; mode >= 0; mode--) {
        CHECK(ideSetUDMAMode(0, mode) && drives[0].udmaMode == (0x40 | mode) && udmaTimings[0] == timings[mode] && udmaTimings[1] == 0xC0);
        CHECK(canWriteUDMA(0, 100, 32) && canReadUDMA(0, 100, 32) && drives[0].udmaMode == (0x40 | mode));
        CHECK(canReadMultiple(1, 100, 20) && drives[0].resetCount == 0);
    }

    // After a failure that needs a reset, it goes back to UDMA2
    CHECK(ideSetUDMAMode(0, 5));
    drives[0].udmaError    = UDMA_STUCK;
    drives[0].udmaFailures = 1;
    CHECK(ideReadUDMA(0, udmaData, 100, 32) != 0 && drives[0].resetCount == 1 && ideInfo[0].isUDMAEnabled == false);
    CHECK(canReadMultiple(0, 100, 20) && drives[0].udmaMode == 0x42 && udmaTimings[0] == 0xC0 && drives[0].lastCommand == IDE_CMD_READ_DMA);

    // Modes and drives that can't
    CHECK(ideSetUDMAMode(0, 6) == false && ideSetUDMAMode(0, -1) == false && ideSetUDMAMode(1, 2) == false && ideSetUDMAMode(2, 2) == false);
    CHECK(canReadMultiple(0, 100, 20) && drives[0].udmaMode == 0x42 && drives[0].lastCommand == IDE_CMD_READ_DMA);
    start();
    drives[0].identify[88] = 0x000F;
    BootIdeInit();
    CHECK(ideSetUDMAMode(0, 3) && ideSetUDMAMode(0, 4) == false);
    drives[0].refusedCommand = IDE_CMD_SET_FEATURES;
    CHECK(ideSetUDMAMode(0, 3) == false);
}

static void testCable(void) {
    // Word 93 and word 76 (SATA) of the hard drive, word 93 of the DVD drive, and the result
    static const uint16_t cables[][4] = {
        {0x6000,      0, 0x6000, 80},
        {0x6000,      0, 0x4000, 80},
        {0x4000,      0, 0x6000, 80},
        {0x4000,      0, 0x4000, 40},
        {     0,      0, 0x4000,  0},
        {     0, 0x0002, 0x4000,  0}, // A SATA drive, only the DVD drive says 40
        {0x4000, 0x0002, 0x4000,  0},
        {0x6000, 0x0002,      0, 80},
        {     0,      0,      0,  0},
    };

    startTest("IDE: number of wires of the cable");
    for (int i = 0; i < sizeof(cables) / sizeof(cables[0]); i++) {
        for (int isHolding = 0; isHolding < 2; isHolding++) {
            start();
            drives[0].identify[93]   = cables[i][0];
            drives[0].identify[76]   = cables[i][1];
            drives[1].identify[93]   = cables[i][2];
            drives[1].isHoldingCable = isHolding;
            BootIdeInit();
            CHECK(ideInfo[0].cableConductors == cables[i][3] && ideInfo[1].cableConductors == cables[i][3]);
            CHECK(ideInfo[0].exists && ideInfo[1].exists && ideReadSector(0, readBack, 5, 0, 512) == 0);
        }
    }
}

static bool isWritten(uint64_t sector, uint32_t count) {
    for (uint32_t i = 0; i < count; i++) {
        if (memcmp(getFakeSector(&drives[0], sector + i), &written[i * 512], 512) != 0) {
            return false;
        }
    }
    return true;
}

static bool canWriteMultiple(uint32_t offset, uint64_t sector, uint32_t count) {
    static const uint8_t zeros[64 * 512];

    CHECK(ideWritePIO(0, zeros, sector, count + 1, 1) == 0);
    memset(udmaData, 0xEE, sizeof(udmaData));
    memcpy(&udmaData[offset], written, count * 512);
    return ideWriteMultiple(0, &udmaData[offset], sector, count, 1) == 0 && isWritten(sector, count) &&
           memcmp(getFakeSector(&drives[0], sector + count), zeros, 512) == 0; // The next one is still the same
}

static bool isUDMAWrite(void) {
    return drives[0].lastCommand == IDE_CMD_WRITE_DMA || drives[0].lastCommand == IDE_CMD_WRITE_DMA_EXT;
}

static void testWriteMultiple(void) {
    static const uint32_t offsets[] = {0, 1, 2, 3, 4, 0xFFFD};
    static const uint32_t counts[]  = {1, 31, 32, 33, 60};

    startTest("IDE: writes of many sectors, with UDMA if possible");
    start();
    BootIdeInit();
    for (int i = 0; i < sizeof(offsets) / sizeof(offsets[0]); i++) {
        for (int j = 0; j < sizeof(counts) / sizeof(counts[0]); j++) {
            CHECK(canWriteMultiple(offsets[i], 0x0FFFFFE0, counts[j]) && isUDMAWrite());
        }
    }
    CHECK(ideWriteMultiple(0, udmaData, 1000, 0, 1) == 0 && drives[0].lastSector == 1000 && drives[0].lastCount == 256);
    CHECK(ideWriteMultiple(0, &udmaData[1], 1000, 0, 1) == 0 && drives[0].lastSector == 1000 + 224 && drives[0].lastCount == 32);
    CHECK(ideWriteMultiple(2, udmaData, 1000, 1, 1) == 1 && usesUDMA(0));

    // PIO for the ones that can't, or if the user has turned it off
    for (int i = 0; i < 4; i++) {
        start();
        drives[0].identify[88] = i == 0 ? 0x0003 : 0x003F;
        drives[0].identify[49] = i == 1 ? 0 : 0x0600;
        BootIdeInit();
        drives[0].refusedCommand          = i == 2 ? IDE_CMD_SET_FEATURES : 0;
        xblastSettings.OSsettings.useUDMA = i != 3;
        CHECK(canWriteMultiple(0, 100, 40) && isUDMAWrite() == false && usesUDMA(0) == false);
        CHECK(canReadMultiple(0, 100, 40) && drives[0].lastCommand == IDE_CMD_READ);
        CHECK(i != 3 || drives[0].udmaMode != 0x42); // The drive isn't changed either
    }
    xblastSettings.OSsettings.useUDMA = 1; // Without a restart
    CHECK(canWriteMultiple(0, 100, 40) && isUDMAWrite() && usesUDMA(0));
}

static void testWriteFallback(void) {
    startTest("IDE: writes go back to PIO if UDMA doesn't work");
    for (int error = UDMA_BAD_SECTOR; error <= UDMA_BUS_ERROR; error++) {
        const bool isStuck = error == UDMA_STUCK || error == UDMA_BUS_ERROR;

        start();
        BootIdeInit();
        drives[0].udmaError = error;
        for (int i = 1; i <= 5; i++) {
            CHECK(canWriteMultiple(i % 2, 100, 20)); // Everything is written
            CHECK(isUDMAWrite() == false && usesUDMA(0) == (isStuck == false && i < 3));
        }
        CHECK(drives[0].resetCount == (isStuck ? 3 : 0) && ideInfo[1].exists);
        CHECK(strcmp(screen, "") == 0);
    }

    // Failures of reads and writes are counted together
    start();
    BootIdeInit();
    drives[0].udmaError = UDMA_BAD_CHECKSUM;
    CHECK(canWriteMultiple(0, 100, 20) && canReadMultiple(0, 100, 20) && usesUDMA(0));
    CHECK(canWriteMultiple(0, 100, 20) && usesUDMA(0) == false);

    // The drive is gone
    start();
    BootIdeInit();
    drives[0].udmaError        = UDMA_STUCK;
    drives[0].isDeadAfterReset = true;
    CHECK(ideWriteMultiple(0, written, 100, 20, 1) == 4 && ideInfo[0].exists == false);
}

// Puts a model string into the words of the IDENTIFY answer, as a real drive would
static void setModel(FakeDrive* drive, const char* model) {
    char text[41];

    memset(text, ' ', 40);
    memcpy(text, model, strlen(model));
    for (int i = 0; i < 40; i++) {
        uint16_t* word = &drive->identify[27 + i / 2];

        if (i % 2 == 0) {
            *word = (*word & 0x00FF) | ((uint8_t)text[i] << 8);
        } else {
            *word = (*word & 0xFF00) | (uint8_t)text[i];
        }
    }
}

// Writes bytes as the ASCII hex the Seagate terminal would print
static void putHex(uint8_t* buffer, const uint8_t* bytes, int count) {
    static const char digits[] = "0123456789abcdef";

    for (int i = 0; i < count; i++) {
        buffer[i * 2]     = digits[bytes[i] >> 4];
        buffer[i * 2 + 1] = digits[bytes[i] & 0x0F];
    }
}

static void testVendorUnlock(void) {
    const uint16_t locked = DRIVE_SECURITY_SUPPORTED | DRIVE_SECURITY_ENABLED | DRIVE_SECURITY_LOCKED;
    uint8_t        user[32], master[32], parsed[32] = {0};

    for (int i = 0; i < 32; i++) {
        user[i]   = i + 1;
        master[i] = 0x80 + i;
    }

    startTest("IDE: vendor-specific unlock");

    // Western Digital, the "module 42" drives. The passwords are read straight from the module.
    start();
    setModel(&drives[0], "WDC WD80EB-00CGC0");
    drives[0].identify[128] = locked;
    memcpy(drives[0].password, user, 32);
    memcpy(drives[0].masterPassword, master, 32);
    drives[0].serviceArea[22] = 2; // Word 11, low byte: two sectors in the module
    memcpy(drives[0].serviceArea + 0x398, master, 32);
    memcpy(drives[0].serviceArea + 0x3B8, user, 32);
    BootIdeInit(); // The EEPROM password is wrong, so the drive stays locked
    CHECK(isDriveLocked(0) && ideCanVendorUnlock(0));
    CHECK(ideVendorUnlock(0) && hasDrivePassword(0) == false);

    // Western Digital, the newer ROYL drives. A record in module 02 points at the passwords.
    start();
    setModel(&drives[0], "WDC WD2500BB-00GUA0");
    drives[0].identify[128] = locked;
    memcpy(drives[0].password, user, 32);
    memcpy(drives[0].serviceArea, "ROYL", 4);
    drives[0].serviceArea[10]   = 2;    // Word 5: the module is this many sectors, plus one
    drives[0].serviceArea[0x7A] = 0x00; // Word 0x3d: the password record is at 0x100
    drives[0].serviceArea[0x7B] = 0x01;
    memcpy(drives[0].serviceArea + 0x104, user, 32);   // record + 4
    memcpy(drives[0].serviceArea + 0x124, master, 32); // record + 4 + 32
    BootIdeInit();
    CHECK(ideVendorUnlock(0) && hasDrivePassword(0) == false);

    // Seagate, read through the diagnostic terminal's hex dump
    start();
    setModel(&drives[0], "ST310014A");
    drives[0].identify[128] = locked;
    memcpy(drives[0].password, user, 32);
    memset(drives[0].serviceArea, 'x', 0x140);
    putHex(drives[0].serviceArea + 0xA8, master, 32);
    putHex(drives[0].serviceArea + 0xF8, user, 32);
    drives[0].serviceAreaLen = 0x140;
    BootIdeInit();
    CHECK(ideCanVendorUnlock(0));
    CHECK(ideVendorUnlock(0) && hasDrivePassword(0) == false);

    // The hex parser on its own: the leading spaces are the terminal's address column
    sgParseHex("    010203ff05", 4, 0x50, parsed);
    CHECK(parsed[0] == 1 && parsed[2] == 3 && parsed[3] == 0xFF && parsed[4] == 5);

    // A model that isn't supported is left alone
    start();
    setModel(&drives[0], "SAMSUNG SP0802N");
    drives[0].identify[128] = locked;
    BootIdeInit();
    CHECK(ideCanVendorUnlock(0) == false && ideVendorUnlock(0) == false);
}

#define READER_COUNT   2
#define READER_SECTORS 24 // The drive can only remember 64

static uint8_t readerStacks[READER_COUNT][THREAD_STACK_SIZE] __attribute__((aligned(16)));
static Thread  readers[READER_COUNT];
static uint8_t readerData[READER_COUNT][READER_SECTORS * 512 + 1] __attribute__((aligned(4)));
static int     readerStatus[READER_COUNT];
static bool    isReadingUDMA; // Or one by one, with PIO

static int     getReader(void) {
    return getCurrentThread() - readers;
}

// Each one its own sectors, the second one to an address that isn't aligned
static void readInThread(void) {
    const int reader     = getReader();
    uint8_t*  data       = &readerData[reader][reader];

    readerStatus[reader] = 0;
    if (isReadingUDMA) {
        readerStatus[reader] = ideReadMultiple(0, data, 1000 + reader * 100, READER_SECTORS);
        return;
    }
    for (int i = 0; i < READER_SECTORS; i++) {
        readerStatus[reader] |= ideReadSectorPIO(0, &data[i * 512], 1000 + reader * 100 + i, 0, 512);
        yieldThread();
    }
}

static void startReader(int reader) {
    memset(readerData[reader], 0, sizeof(readerData[reader]));
    startThread(&readers[reader], "Reader", readInThread, readerStacks[reader], THREAD_STACK_SIZE);
}

static bool hasRead(int reader) {
    return readers[reader].hasEnded && readerStatus[reader] == 0 && memcmp(&readerData[reader][reader], &written[reader * 512], READER_SECTORS * 512) == 0;
}

static void startWithReaders(void) {
    start();
    BootIdeInit();
    for (int i = 0; i < READER_COUNT; i++) {
        CHECK(ideWriteMultiple(0, &written[i * 512], 1000 + i * 100, READER_SECTORS, 1) == 0);
        startReader(i);
    }
    drives[0].udmaCount = 0;
}

// Returns how many times it had to be run
static int finishReader(int reader) {
    int count = 0;

    while (readers[reader].hasEnded == false) {
        runThread(&readers[reader]);
        count++;
    }
    return count;
}

// The drive checks that it gets no command while it's busy
static void testThreadsTogether(void) {
    startTest("IDE: several threads use the drives");
    for (int udma = 0; udma < 2; udma++) {
        int loops     = 0;

        isReadingUDMA = udma;
        startWithReaders();
        while (readers[0].hasEnded == false || readers[1].hasEnded == false) {
            runThread(&readers[0]);
            runThread(&readers[1]);
            // The main loop too, with both drives
            CHECK(ideWriteSector(0, &written[loops % 50 * 512], 5000 + loops % 8, 1) == 0);
            CHECK(ideReadSector(0, readBack, 5000 + loops % 8, 0, 512) == 0 && memcmp(readBack, &written[loops % 50 * 512], 512) == 0);
            CHECK(ideReadSector(1, readBack, 5, 0, 2048) == 0);
            loops++;
        }
        CHECK(loops > 1 && hasRead(0) && hasRead(1) && driveLock.count == 0);
        CHECK(drives[0].resetCount == 0 && ideInfo[0].udmaFailures == 0);
    }
}

static void testThreadTimeouts(void) {
    int count;

    startTest("IDE: the main loop goes on while the drive is busy");
    isReadingUDMA = true;
    startWithReaders();
    count = finishReader(0);
    CHECK(count > 1 && hasRead(0));

    // The main loop needs longer than the timeouts, but the drive is done after that
    startReader(0);
    for (int i = 1; i < count - 1; i++) {
        runThread(&readers[0]);
    }
    CHECK(readers[0].hasEnded == false);
    ticks += 60000 * TIMER_TICKS_PER_MS;
    finishReader(0);
    CHECK(hasRead(0) && drives[0].resetCount == 0 && ideInfo[0].udmaFailures == 0);

    // The drive is stuck for 10 s
    startReader(0);
    drives[0].udmaError       = UDMA_STUCK;
    drives[0].udmaFailures    = 1;
    const uint32_t startTicks = ticks;
    count                     = finishReader(0);
    CHECK(count > 1000 && (ticks - startTicks) / TIMER_TICKS_PER_MS >= 10000);
    CHECK(hasRead(0) && drives[0].resetCount == 1 && driveLock.count == 0);
}

static void pressPowerButton(void) {
    mainLoop = NULL;
    ideStandby();
}

static void testThreadStandby(void) {
    startTest("IDE: standby while something reads");
    for (int udma = 0; udma < 2; udma++) {
        isReadingUDMA = udma;
        startWithReaders();
        runThread(&readers[0]);
        CHECK(readers[0].hasEnded == false && driveLock.count > 0 && driveLock.owner == &readers[0]);
        ideStandby(); // After the transfer
        CHECK(drives[0].standbyCount == 1 && drives[0].lastCommand == IDE_CMD_STANDBY_IMMEDIATE && driveLock.count == 0);
        CHECK(drives[0].resetCount == 0);
        finishReader(0);
        CHECK(hasRead(0));
    }

    // The main loop itself uses the drive. It shows a message for some time, and the button is pressed then.
    start();
    drives[0].refusedCommand = IDE_CMD_SET_MULTIPLE_MODE;
    mainLoop                 = pressPowerButton;
    BootIdeInit();
    CHECK(mainLoop == NULL && drives[0].standbyCount == 1 && driveLock.count == 0);
}

void testIde(void) {
    testDetection();
    testBrokenDVDDrive();
    testSectors();
    testStandby();
    testErrors();
    testPasswords();
    testVendorUnlock();
    testSMART();
    testDVD();
    testUDMA();
    testUDMAErrors();
    testUDMAWrites();
    testReadMultiple();
    testReadFallback();
    testSingleSectors();
    testUDMAModes();
    testCable();
    testWriteMultiple();
    testWriteFallback();
    testThreadsTogether();
    testThreadTimeouts();
    testThreadStandby();
}
